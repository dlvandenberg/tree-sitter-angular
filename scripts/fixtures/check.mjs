// Usage: node scripts/fixtures/check.mjs
// Runs every check of this checkout against test/fixtures and prints one line for each. A failed
// check also prints what differs. Exits 1 when a check fails.
import { execFileSync, spawnSync } from "node:child_process";
import { existsSync, readdirSync, readFileSync, rmSync, statSync } from "node:fs";
import { join } from "node:path";
import { generated } from "./build-corpus.mjs";
import { editGate } from "./edit-gate.mjs";
import { angularVerdict, buildNative, buildWasm, cli, fixtures, parserFor, readNativeDump, readSets, root, runNativeDump, scratch, templates, treeRow, typeOf, walk, writeNativeInputs } from "./lib.mjs";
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

// The words Angular's expression lexer reads as keywords (KEYWORDS in expression_parser/lexer.ts).
const KEYWORDS = ["var", "let", "as", "null", "undefined", "true", "false", "if", "else", "this", "typeof", "void", "in", "instanceof"];

// An expression in each other place that holds one, for the keyword check to add to a template.
const EXPRESSION_PLACES = [
	"@if (a.b) {<i>x</i>} @else if (a.b) {<i>x</i>}",
	"@for (item of a.b; track a.b) {<i>x</i>}",
	"@switch (a.b) { @case (a.b) {<i>x</i>} }",
	"@defer (when a.b; prefetch when a.b) {<i>x</i>}",
	"@let value = a.b;",
	'<p [a]="a.b" (b)="a.b" [(c)]="a.b" title="{{ a.b }}" *ngIf="a.b">{{ a.b }}</p>',
	'<p *ngFor="let item of a.b">{a.b, select, x {y} other {z}}</p>',
];

// Each node of a tree that does not lie inside [start, end], as its depth, field, type, missing and
// error flags and range, with `shift` added to the offsets at or after `end`.
function nodesOutside(tree, start, end, shift = 0) {
	const nodes = [];
	walk(tree, (node, field, depth) => {
		if (node.startIndex >= start && node.endIndex <= end) return;
		const flags = (node.isMissing ? "M" : "") + (node.isError ? "E" : "");
		const at = (index) => (index >= end ? index + shift : index);
		nodes.push(`${depth} ${field ?? ""}:${typeOf(node)} ${at(node.startIndex)}-${at(node.endIndex)} ${flags}`);
	});
	return nodes;
}

// Typing a name where an expression starts passes through words that Angular's expression lexer reads
// as keywords, as `in` on the way to `input.value`. Each expression that starts with a name, in the
// ng new template with EXPRESSION_PLACES added before its first interpolation, becomes each keyword
// alone, and each keyword before the `.` of a member access when one follows the name. Every node
// outside the expression must stay the same, so an error for the keyword stays inside it. Only
// places where Angular reports an error for `in` count, which are the places it reads as an
// expression.
export function keywordsStayInTheirExpression(parser, template = readFileSync(join(fixtures, "ng-new.html"), "utf8")) {
	const lines = template.split("\n");
	const at = lines.findIndex((line) => line.includes("{{"));
	const text = [...lines.slice(0, at), ...EXPRESSION_PLACES, ...lines.slice(at)].join("\n");
	const tree = parser.parse(text);
	// The start of each expression that starts with a name, the end of that name and of the expression.
	const expressions = new Map();
	walk(tree, (node) => {
		let first = node;
		while (first.childCount) first = first.child(0);
		if (node.type !== "expression" || first.type !== "identifier" || first.startIndex !== node.startIndex) return;
		const end = Math.max(node.endIndex, expressions.get(node.startIndex)?.end ?? 0);
		expressions.set(node.startIndex, { name: first.endIndex, end });
	});
	const errors = angularVerdict(text).errors;
	const places = [...expressions].filter(([start, { name }]) => angularVerdict(text.slice(0, start) + "in" + text.slice(name)).errors > errors);
	const edits = places.flatMap(([start, { name, end }]) =>
		KEYWORDS.flatMap((word) => [end, ...(text[name] === "." ? [name] : [])].map((replaced) => ({ start, end, word, replaced }))),
	);
	const wide = [];
	for (const { start, end, word, replaced } of edits) {
		const shift = word.length - (replaced - start);
		const edited = text.slice(0, start) + word + text.slice(replaced);
		const editedTree = parser.parse(edited);
		const [before, after] = [nodesOutside(tree, start, end, shift), nodesOutside(editedTree, start, end + shift)];
		editedTree.delete();
		if (before.join("\n") === after.join("\n")) continue;
		let index = 0;
		while (before[index] === after[index]) index++;
		wide.push(`${JSON.stringify(edited.slice(Math.max(0, start - 10), end + shift + 10))}: ${after[index] ?? "no node"} where ${JSON.stringify(text.slice(start, end))} has ${before[index] ?? "no node"}`);
	}
	if (tree.rootNode.hasError) wide.unshift("the template with every place has an error");
	tree.delete();
	return { ok: places.length > 0 && !wide.length, summary: `${edits.length - wide.length} of ${edits.length} keywords typed at the start of ${places.length} expressions in test/fixtures/ng-new.html keep the tree outside the expression`, different: wide };
}

// What an expression holds while a second operand, a string after a name or a stray closer is typed
// after a whole operand: Angular reports an error for the token after the operand.
const AFTER_OPERAND = ["a b", 'i"key" | translate', "a 'k'", "a 1", "a; b", "a)", "a, b"];

// Each interpolation of the ng new template with EXPRESSION_PLACES added, in text and in an attribute
// value, holds each of AFTER_OPERAND in turn, with and without spaces inside the braces. The
// interpolation must stay an interpolation and every node outside it must stay the same, so the
// error stays inside it and the end tag after it stays an end tag. Only edits Angular reports a new
// error for count, and none that holds the quote of the attribute value it stands in, which ends
// that value.
export function tokensAfterAnOperandStayInTheirInterpolation(parser, template = readFileSync(join(fixtures, "ng-new.html"), "utf8")) {
	const lines = template.split("\n");
	const at = lines.findIndex((line) => line.includes("{{"));
	const text = [...lines.slice(0, at), ...EXPRESSION_PLACES, ...lines.slice(at)].join("\n");
	const tree = parser.parse(text);
	const errors = angularVerdict(text).errors;
	const edits = tree.rootNode.descendantsOfType("interpolation").flatMap(({ startIndex: start, endIndex: end, parent }) => {
		const quote = parent.type === "quoted_attribute_value" ? text[parent.startIndex] : null;
		return AFTER_OPERAND.filter((expression) => !expression.includes(quote)).flatMap((expression) => [`{{ ${expression} }}`, `{{${expression}}}`].map((insert) => ({ start, end, insert })));
	}).filter(({ start, end, insert }) => angularVerdict(text.slice(0, start) + insert + text.slice(end)).errors > errors);
	const wide = [];
	for (const { start, end, insert } of edits) {
		const shift = insert.length - (end - start);
		const edited = text.slice(0, start) + insert + text.slice(end);
		const editedTree = parser.parse(edited);
		const kept = editedTree.rootNode.descendantsOfType("interpolation").some((node) => node.startIndex === start && node.endIndex === end + shift);
		const [before, after] = [nodesOutside(tree, start, end, shift), nodesOutside(editedTree, start, end + shift)];
		editedTree.delete();
		if (kept && before.join("\n") === after.join("\n")) continue;
		let index = 0;
		while (before[index] === after[index] && index < before.length) index++;
		wide.push(`${JSON.stringify(edited.slice(Math.max(0, start - 10), end + shift + 10))}: ${kept ? "" : "no interpolation, "}${after[index] ?? "no node"} where ${JSON.stringify(text.slice(start, end))} has ${before[index] ?? "no node"}`);
	}
	if (tree.rootNode.hasError) wide.unshift("the template with every place has an error");
	tree.delete();
	return { ok: edits.length > 0 && !wide.length, summary: `${edits.length - wide.length} of ${edits.length} tokens typed after an operand in the interpolations of test/fixtures/ng-new.html keep the interpolation and the tree outside it`, different: wide };
}

// An interpolation whose expression starts with a string that a pipe follows, in text and in an
// attribute value, for the check of names and keywords typed before an expression.
const STRING_THEN_PIPE = `<p title='{{ "key" | translate }}'>{{ "key" | translate }}</p>`;

// Each named node inside [start, end] other than an ERROR, as its type and its range with `shift`
// added, without the node that spans the whole of it.
function namedNodesInside(tree, start, end, shift = 0) {
	const nodes = [];
	walk(tree, (node) => {
		if (!node.isNamed || node.isError || node.startIndex < start || node.endIndex > end || node.endIndex - node.startIndex === end - start) return;
		nodes.push(`${node.type} ${node.startIndex + shift}-${node.endIndex + shift}`);
	});
	return nodes;
}

// Typing a name before an expression passes through a name that stands right before it, as the `i`
// of `i"key" | translate`, and through keywords, as the `in` of `in"key" | translate` on the way to
// `input`. Each interpolation of the ng new template with EXPRESSION_PLACES and STRING_THEN_PIPE
// added gets a name and each of KEYWORDS right before its expression, with and without a space
// after it. The interpolation must stay an interpolation, every node outside it must stay the same,
// and every named node of the expression must stay with its type and its range, so the expression
// keeps its colors while the name is typed. Only edits Angular reports a new error for count.
export function namesBeforeAnExpressionKeepTheExpression(parser, template = readFileSync(join(fixtures, "ng-new.html"), "utf8")) {
	const lines = template.split("\n");
	const at = lines.findIndex((line) => line.includes("{{"));
	const text = [...lines.slice(0, at), ...EXPRESSION_PLACES, STRING_THEN_PIPE, ...lines.slice(at)].join("\n");
	const tree = parser.parse(text);
	const errors = angularVerdict(text).errors;
	const edits = tree.rootNode.descendantsOfType("interpolation").flatMap(({ startIndex: start, endIndex: end, namedChildren: [expression] }) =>
		["i", ...KEYWORDS].flatMap((word) => [word, `${word} `]).map((insert) => ({ start, end, at: expression.startIndex, insert })),
	).filter(({ at, insert }) => angularVerdict(text.slice(0, at) + insert + text.slice(at)).errors > errors);
	const wide = [];
	for (const { start, end, at, insert } of edits) {
		const shift = insert.length;
		const edited = text.slice(0, at) + insert + text.slice(at);
		const editedTree = parser.parse(edited);
		const interpolation = editedTree.rootNode.descendantsOfType("interpolation").some((node) => node.startIndex === start && node.endIndex === end + shift);
		const [before, after] = [nodesOutside(tree, start, end, shift), nodesOutside(editedTree, start, end + shift)];
		const kept = new Set(namedNodesInside(editedTree, start, end + shift));
		const lost = namedNodesInside(tree, at, end, shift).filter((node) => !kept.has(node));
		editedTree.delete();
		if (interpolation && !lost.length && before.join("\n") === after.join("\n")) continue;
		let index = 0;
		while (before[index] === after[index] && index < before.length) index++;
		const outside = index < Math.max(before.length, after.length) ? `${after[index] ?? "no node"} where ${JSON.stringify(text.slice(start, end))} has ${before[index] ?? "no node"}` : "";
		wide.push(`${JSON.stringify(edited.slice(start, end + shift))}: ${[interpolation ? "" : "no interpolation", lost.length ? `no ${lost.join(", ")}` : "", outside].filter(Boolean).join(", ")}`);
	}
	if (tree.rootNode.hasError) wide.unshift("the template with every place has an error");
	tree.delete();
	return { ok: edits.length > 0 && !wide.length, summary: `${edits.length - wide.length} of ${edits.length} names and keywords typed before the expression of an interpolation in test/fixtures/ng-new.html keep the interpolation, the tree outside it and the named nodes of the expression`, different: wide };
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
		() => keywordsStayInTheirExpression(parser),
		() => tokensAfterAnOperandStayInTheirInterpolation(parser),
		() => namesBeforeAnExpressionKeepTheExpression(parser),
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
