import { execFileSync } from "node:child_process";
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

export function write(path, content) {
	if (existsSync(path) && readFileSync(path, "utf8") === content) return;
	writeFileSync(path, content);
	console.log(`wrote ${path.slice(root.length + 1)} (${Buffer.byteLength(content)} bytes)`);
}
