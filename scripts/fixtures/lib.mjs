import { execFileSync, spawnSync } from "node:child_process";
import { createHash } from "node:crypto";
import { existsSync, mkdirSync, readdirSync, readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { parseTemplate } from "@angular/compiler";
import { Language, Parser } from "web-tree-sitter";

export const root = join(import.meta.dirname, "../..");
export const fixtures = join(root, "test/fixtures");
export const scratch = join(root, "build/fixtures");
export const cli = join(import.meta.dirname, "node_modules/.bin/tree-sitter");

export const readJsonl = (path) => readFileSync(path, "utf8").split("\n").filter(Boolean).map((line) => JSON.parse(line));
export const jsonl = (rows) => rows.map((row) => `${JSON.stringify(row)}\n`).join("");
export const sha256 = (text) => createHash("sha256").update(text).digest("hex");

// `templates` and `trees` are folders of <set>.jsonl files. A row stays in the set it was added to.
export function readSets(kind) {
	const dir = join(fixtures, kind);
	if (!existsSync(dir)) return [];
	return readdirSync(dir).filter((name) => name.endsWith(".jsonl")).sort().map((name) => [name.slice(0, -".jsonl".length), readJsonl(join(dir, name))]);
}
export function writeSets(kind, sets) {
	mkdirSync(join(fixtures, kind), { recursive: true });
	for (const [set, rows] of sets) write(join(fixtures, kind, `${set}.jsonl`), jsonl(rows));
}
export const templates = () => readSets("templates").flatMap(([, rows]) => rows);

function build(output, ...flags) {
	mkdirSync(scratch, { recursive: true });
	execFileSync(cli, ["build", ...flags, "-o", output, root], { stdio: ["ignore", "ignore", "inherit"] });
	return output;
}
export const buildWasm = () => build(join(scratch, "angular.wasm"), "--wasm");
export const buildNative = () => build(join(scratch, "angular.so"));

export async function parserFor(wasm) {
	await Parser.init();
	const parser = new Parser();
	parser.setLanguage(await Language.load(wasm));
	return parser;
}

// Angular's reading of a template: the error count of parseTemplate, or -1 when the compiler throws.
export function angularVerdict(template) {
	try {
		const errors = parseTemplate(template, "template.html", {}).errors ?? [];
		return { errors: errors.length, first: errors[0]?.msg ?? null };
	} catch (error) {
		return { errors: -1, first: String(error.message) };
	}
}

// Calls visit(node, field, depth) for every node of the tree, named and unnamed, in document order.
export function walk(tree, visit) {
	const cursor = tree.walk();
	let depth = 0;
	for (;;) {
		visit(cursor.currentNode, cursor.currentFieldName, depth);
		if (cursor.gotoFirstChild()) {
			depth++;
			continue;
		}
		while (!cursor.gotoNextSibling()) {
			if (!cursor.gotoParent()) return;
			depth--;
		}
	}
}

export const typeOf = (node) => (node.isNamed ? node.type : JSON.stringify(node.type));

// One row per node: depth, field, type, index range, and the missing, error, extra and has-error
// flags. Two trees are the same tree exactly when their dumps are equal.
export function dump(tree) {
	const rows = [];
	walk(tree, (node, field, depth) => {
		const flags = (node.isMissing ? "M" : "") + (node.isError ? "E" : "") + (node.isExtra ? "X" : "") + (node.hasError ? "h" : "");
		rows.push(`${depth} ${field ?? ""}:${typeOf(node)} ${node.startIndex}-${node.endIndex} ${flags}`);
	});
	return rows.join("\n");
}

export function treeRow(parser, { id, template }) {
	const tree = parser.parse(template);
	const row = { id, error: tree.rootNode.hasError, sha256: sha256(dump(tree)) };
	tree.delete();
	return row;
}

// The native build's trees come from native-dump.c, linked against the tree-sitter runtime that
// pkg-config finds. It must be the release of the web-tree-sitter that parses the WASM build.
function buildNativeDump() {
	const { version } = JSON.parse(readFileSync(join(import.meta.dirname, "node_modules/web-tree-sitter/package.json"), "utf8"));
	const found = execFileSync("pkg-config", ["--modversion", "tree-sitter"], { encoding: "utf8" }).trim();
	if (found !== version) throw new Error(`pkg-config finds tree-sitter ${found}, and web-tree-sitter is ${version}`);
	const flags = execFileSync("pkg-config", ["--cflags", "--libs", "tree-sitter"], { encoding: "utf8" }).trim().split(/\s+/);
	const output = join(scratch, "native-dump");
	mkdirSync(scratch, { recursive: true });
	execFileSync("cc", ["-O1", "-o", output, join(import.meta.dirname, "native-dump.c"), ...flags]);
	return output;
}

// The templates as native-dump.c reads them: UTF-16, as web-tree-sitter gives them to the WASM build,
// so both builds count their ranges in the same units and a lone surrogate stays what it is.
export function writeNativeInputs(templates, path) {
	const records = templates.flatMap((template) => {
		const length = Buffer.alloc(4);
		length.writeUInt32LE(template.length);
		return [length, Buffer.from(template, "utf16le")];
	});
	writeFileSync(path, Buffer.concat(records));
}
export const runNativeDump = (library, inputs) => spawnSync(buildNativeDump(), [library, "tree_sitter_angular", inputs], { encoding: "utf8", maxBuffer: 2 ** 31 - 1 });

// One { error, sha256 } per template, as treeRow gives for the WASM build. Throws unless the run
// ended on its own with exit 0 and printed a whole tree for every template, in order.
export function readNativeDump({ status, signal, stdout, stderr, error }, count) {
	if (error) throw error;
	if (signal || status !== 0) throw new Error(`native-dump ${signal ? `was stopped by ${signal}` : `exited with ${status}`}: ${stderr.trim()}`);
	const parts = stdout.split(/^# end (\d+) ([01])\n/m);
	const rows = [];
	for (let index = 0; index * 3 + 2 < parts.length; index++) {
		const [tree, ended, flag] = parts.slice(index * 3, index * 3 + 3);
		const start = `# ${index}\n`;
		if (!tree.startsWith(start) || Number(ended) !== index) throw new Error(`native-dump printed something else where the tree of template ${index} belongs`);
		rows.push({ error: flag === "1", sha256: sha256(tree.slice(start.length, -1)) });
	}
	if (rows.length !== count || parts.at(-1) !== "") throw new Error(`native-dump printed ${rows.length} of ${count} trees`);
	return rows;
}

export function write(path, content) {
	if (existsSync(path) && readFileSync(path, "utf8") === content) return;
	writeFileSync(path, content);
	console.log(`wrote ${path.slice(root.length + 1)} (${Buffer.byteLength(content)} bytes)`);
}
