// Usage: node scripts/fixtures/check.mjs
// Runs every check of this checkout against test/fixtures and prints one line for each. A failed
// check also prints what differs. Exits 1 when a check fails.
import { execFileSync, spawnSync } from "node:child_process";
import { existsSync, readdirSync, readFileSync, rmSync, statSync } from "node:fs";
import { join } from "node:path";
import { generated } from "./build-corpus.mjs";
import { editGate } from "./edit-gate.mjs";
import { angularVerdict, buildNative, buildWasm, cli, fixtures, parserFor, readNativeDump, readSets, root, runNativeDump, scratch, templates, treeRow, writeNativeInputs } from "./lib.mjs";
import { treeGate } from "./tree-gate.mjs";

const few = (items) => [...items.slice(0, 20), ...(items.length > 20 ? [`and ${items.length - 20} more`] : [])];

function generateLeavesSourceUnchanged() {
	const output = join(scratch, "generated");
	rmSync(output, { recursive: true, force: true });
	execFileSync(cli, ["generate", "-o", output], { cwd: root });
	const files = readdirSync(output, { recursive: true }).filter((name) => statSync(join(output, name)).isFile());
	const different = files.filter((name) => {
		const source = join(root, "src", name);
		return !existsSync(source) || !readFileSync(source).equals(readFileSync(join(output, name)));
	});
	return { ok: files.includes("parser.c") && !different.length, summary: `${files.length - different.length} of ${files.length} generated files match src/`, different };
}

// The counts of the generated parser, and its WASM build with room for another toolchain's output.
export const LIMITS = { "parser states": 1343, "large states": 2, "lexer states": 342, "WASM bytes": 228 * 1024 };

export function checkSize(source, bytes) {
	const count = (name) => Number(new RegExp(`^#define ${name} (\\d+)$`, "m").exec(source)?.[1]);
	const lexer = /^static bool ts_lex\([^)]*\) \{[^]*?^\}/m.exec(source)?.[0];
	const sizes = [
		["parser states", count("STATE_COUNT")],
		["large states", count("LARGE_STATE_COUNT")],
		["lexer states", lexer?.match(/^\s*case \d+:/gm)?.length],
		["WASM bytes", bytes],
	].map(([name, actual]) => [name, actual, LIMITS[name]]);
	const describe = ([name, actual, limit]) => `${name} ${actual}/${limit}`;
	const different = sizes.filter(([name, actual, limit]) => !Number.isInteger(actual) || actual < (name === "large states" ? 0 : 1) || actual > limit).map(describe);
	return { ok: !different.length, summary: sizes.map(describe).join(", "), different };
}

function corpusTestsPass(library) {
	const { stdout, status, stderr } = spawnSync(cli, ["test", "-l", library, "--lang-name", "angular"], { cwd: root, encoding: "utf8", maxBuffer: 1 << 30 });
	const plain = stdout.replace(/\x1b\[[0-9;]*m/g, "");
	const [, total, passed] = /Total parses: (\d+); successful parses: (\d+)/.exec(plain) ?? [];
	return { ok: status === 0 && total > 0 && total === passed, summary: `${passed} of ${total} corpus tests pass`, different: [stderr, ...plain.split("\n").filter((line) => line.includes("✗"))].filter(Boolean) };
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

// The native build and the WASM build give the same full tree for every template: every node, named
// and unnamed, with its field, type, range and flags, and the root's error flag. The tree gate hashes
// the trees of the WASM build, so this ties the native build to the same trees. A native run that
// stops early or prints fewer trees than there are templates fails, whatever it printed.
export function nativeMatchesWasm(rows, library, parser) {
	const inputs = join(scratch, "native-inputs.bin");
	writeNativeInputs(rows.map((row) => row.template), inputs);
	let native;
	try {
		native = readNativeDump(runNativeDump(library, inputs), rows.length);
	} catch (error) {
		return { ok: false, summary: `the native build gave no full tree for each of the ${rows.length} templates`, different: [error.message] };
	}
	const different = rows.filter((row, index) => {
		const viaWasm = treeRow(parser, row);
		return viaWasm.sha256 !== native[index].sha256 || viaWasm.error !== native[index].error;
	}).map((row) => row.id);
	return { ok: different.length === 0, summary: `native and WASM builds give the same full tree for ${rows.length - different.length} of ${rows.length} templates`, different };
}

// The two unfinished interpolations an editor shows most while `{{` is typed, which Angular reads as
// an interpolation with an error. Inserted as a line of their own before each line of a larger
// template where Angular reads them that way, neither may leave an ERROR node over half of the
// template, which would leave the rest of it with no structure.
export function unfinishedInterpolationsStayLocal(parser, template = readFileSync(join(fixtures, "ng-new.html"), "utf8")) {
	const lines = template.split("\n");
	const wide = [];
	let places = 0;
	for (const insert of ["{{ }}", "{{ a. }}"]) {
		const errors = angularVerdict(insert).errors;
		for (let line = 0; line <= lines.length; line++) {
			const edited = [...lines.slice(0, line), insert, ...lines.slice(line)].join("\n");
			if (angularVerdict(edited).errors !== errors) continue;
			places++;
			const tree = parser.parse(edited);
			const widest = Math.max(0, ...tree.rootNode.descendantsOfType("ERROR").map((node) => node.endIndex - node.startIndex));
			tree.delete();
			if (widest * 2 > edited.length) wide.push(`${insert} before line ${line + 1}: an ERROR over ${widest} of ${edited.length} characters`);
		}
	}
	return { ok: places > 0 && !wide.length, summary: `${places - wide.length} of ${places} unfinished interpolations in test/fixtures/ng-new.html keep every ERROR under half of the template`, different: wide };
}

// check.test.mjs breaks one thing at a time and expects the check for it to fail.
function controlsFailTheirCheck() {
	const { stdout, status } = spawnSync(process.execPath, ["--test", "--test-reporter=tap", join(import.meta.dirname, "check.test.mjs")], { encoding: "utf8" });
	const count = (name) => Number(new RegExp(`^# ${name} (\\d+)$`, "m").exec(stdout)?.[1]);
	return { ok: status === 0 && count("tests") > 0 && count("pass") === count("tests"), summary: `${count("pass")} of ${count("tests")} tests of the checker pass`, different: stdout.split("\n").filter((line) => line.startsWith("not ok")) };
}

async function generatedFilesAreCurrent() {
	const files = await generated();
	const stale = [...files].filter(([path, content]) => !existsSync(join(root, path)) || readFileSync(join(root, path), "utf8") !== content).map(([path]) => path);
	const extra = readdirSync(join(root, "test/corpus/angular")).map((name) => `test/corpus/angular/${name}`).filter((path) => !files.has(path));
	return { ok: stale.length + extra.length === 0, summary: `${files.size - stale.length} of ${files.size} generated files are what build-corpus.mjs writes`, different: [...stale, ...extra] };
}

if (import.meta.main) {
	const rows = templates();
	const wasm = buildWasm();
	const library = buildNative();
	const parser = await parserFor(wasm);
	const checks = [
		generateLeavesSourceUnchanged,
		() => checkSize(readFileSync(join(root, "src/parser.c"), "utf8"), statSync(wasm).size),
		() => corpusTestsPass(library),
		() => manifestIsSound(rows),
		() => treeGate(parser),
		() => nativeMatchesWasm(rows, library, parser),
		() => unfinishedInterpolationsStayLocal(parser),
		controlsFailTheirCheck,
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
}
