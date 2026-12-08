// Usage: node scripts/fixtures/check.mjs
// Runs every check of this checkout against test/fixtures and prints one line for each. A failed
// check also prints what differs. Exits 1 when a check fails.
import { execFileSync, spawnSync } from "node:child_process";
import { existsSync, mkdirSync, readdirSync, readFileSync, rmSync, statSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { generated } from "./build-corpus.mjs";
import { editGate } from "./edit-gate.mjs";
import { angularVerdict, buildNative, buildWasm, cli, fixtures, parserFor, readSets, root, scratch, sha256, templates } from "./lib.mjs";
import { treeGate } from "./tree-gate.mjs";

const run = (args, options) => spawnSync(cli, args, { cwd: root, encoding: "utf8", maxBuffer: 1 << 30, ...options });
const few = (items) => [...items.slice(0, 20), ...(items.length > 20 ? [`and ${items.length - 20} more`] : [])];

function generateLeavesSourceUnchanged() {
	const { status } = run(["generate"]);
	const changed = execFileSync("git", ["status", "--porcelain", "--", "src"], { cwd: root, encoding: "utf8" }).split("\n").filter(Boolean);
	return { ok: status === 0 && changed.length === 0, summary: `generate leaves ${changed.length} files of src/ changed`, different: changed };
}

function corpusTestsPass(library) {
	const { stdout } = run(["test", "-l", library, "--lang-name", "angular"]);
	const plain = stdout.replace(/\x1b\[[0-9;]*m/g, "");
	const [, total, passed] = /Total parses: (\d+); successful parses: (\d+)/.exec(plain) ?? [];
	return { ok: total > 0 && total === passed, summary: `${passed} of ${total} corpus tests pass`, different: plain.split("\n").filter((line) => line.includes("✗")) };
}

function manifestIsSound(rows) {
	const problems = [];
	const ids = new Set();
	const texts = new Set();
	for (const row of rows) {
		if (ids.has(row.id)) problems.push(`${row.id}: the id is taken twice`);
		if (texts.has(row.template)) problems.push(`${row.id}: the template is in the manifest twice`);
		if (!row.constructs?.length) problems.push(`${row.id}: no construct tag`);
		const { errors, first } = angularVerdict(row.template);
		if (errors !== row.angular.errors || first !== row.angular.first) problems.push(`${row.id}: Angular gives ${errors} errors, the manifest says ${row.angular.errors}`);
		ids.add(row.id);
		texts.add(row.template);
	}
	for (const kind of ["templates", "trees", "."]) {
		for (const name of readdirSync(join(fixtures, kind)).filter((name) => name.includes("."))) {
			const { size } = statSync(join(fixtures, kind, name));
			if (size > 5e6) problems.push(`test/fixtures/${kind}/${name}: ${size} bytes, over 5 MB`);
		}
	}
	const recorded = readSets("trees").flatMap(([, trees]) => trees);
	if (recorded.length !== rows.length || recorded.some(({ id }) => !ids.has(id))) problems.push("test/fixtures/trees and test/fixtures/templates hold different ids");
	return { ok: problems.length === 0, summary: `${problems.length} problems in ${rows.length} templates: each has a unique id and text, a construct tag, Angular's verdict and a tree, in files under 5 MB`, different: problems };
}

// The native build and the WASM build print the same `parse --cst` text for every template. The
// tree gate hashes the trees of the WASM build, so this ties the native build to the same trees.
function nativeMatchesWasm(rows, library, wasm) {
	const dir = join(scratch, "inputs");
	rmSync(dir, { recursive: true, force: true });
	mkdirSync(dir, { recursive: true });
	const paths = rows.map((row, index) => join(dir, `${index}.html`));
	rows.forEach((row, index) => writeFileSync(paths[index], row.template));
	writeFileSync(join(dir, "paths.txt"), paths.join("\n"));
	const withoutTiming = (text) => text.replace(/\tParse: +[\d.]+ ms\t +\d+ bytes\/ms/g, "");
	const native = withoutTiming(run(["parse", "--cst", "-l", library, "--lang-name", "angular", "--paths", join(dir, "paths.txt")]).stdout);
	const wasmLibraries = join(scratch, "wasm-lib");
	const viaWasm = withoutTiming(run(["parse", "--wasm", "--cst", "--paths", join(dir, "paths.txt")], { env: { ...process.env, TREE_SITTER_LIBDIR: wasmLibraries } }).stdout);
	const built = join(wasmLibraries, "angular.wasm");
	const sameBuild = existsSync(built) && sha256(readFileSync(built)) === sha256(readFileSync(wasm));
	const ok = sameBuild && native.length > 0 && native === viaWasm;
	return { ok, summary: `native and WASM builds print ${ok ? "the same" : "DIFFERENT"} parse --cst text for ${rows.length} templates (${native.split("\n").length} lines)`, different: sameBuild ? [] : ["the CLI's WASM build is not the build the tree gate parsed with"] };
}

async function generatedFilesAreCurrent() {
	const files = await generated();
	const stale = [...files].filter(([path, content]) => !existsSync(join(root, path)) || readFileSync(join(root, path), "utf8") !== content).map(([path]) => path);
	const extra = readdirSync(join(root, "test/corpus/angular")).map((name) => `test/corpus/angular/${name}`).filter((path) => !files.has(path));
	return { ok: stale.length + extra.length === 0, summary: `${files.size - stale.length} of ${files.size} generated files are what build-corpus.mjs writes`, different: [...stale, ...extra] };
}

const rows = templates();
const wasm = buildWasm();
const library = buildNative();
const parser = await parserFor(wasm);
const checks = [
	generateLeavesSourceUnchanged,
	() => corpusTestsPass(library),
	() => manifestIsSound(rows),
	() => treeGate(parser),
	() => nativeMatchesWasm(rows, library, wasm),
	generatedFilesAreCurrent,
	() => editGate(parser),
];
let failed = false;
for (const check of checks) {
	const { ok, summary, different = [] } = await check();
	console.log(`${ok ? "ok  " : "FAIL"} ${summary}`);
	if (!ok) for (const line of few(different)) console.log(`     ${line}`);
	failed ||= !ok;
}
process.exit(failed ? 1 : 0);
