// Usage: node --test scripts/fixtures/check.test.mjs
// Each test breaks one thing a check must catch and expects that check to fail.
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { cpSync, readFileSync, rmSync, statSync, truncateSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { test } from "node:test";
import { checkSize, keywordsStayInTheirExpression, LIMITS, namesBeforeAnExpressionKeepTheExpression, nativeMatchesWasm, tokensAfterAnOperandStayInTheirInterpolation, unfinishedInterpolationsStayLocal } from "./check.mjs";
import { buildNative, buildWasm, cli, parserFor, readNativeDump, readSets, root, runNativeDump, scratch, writeNativeInputs } from "./lib.mjs";
import { treeGate } from "./tree-gate.mjs";

const rows = ["{{ a &plus; b }}", '<p [a]="x">\u{1f600}</p>', "<p", "@if (a) {"].map((template, index) => ({ id: `control/${index}`, template }));
const parser = await parserFor(buildWasm());
const library = buildNative();
const inputs = join(scratch, "control-inputs.bin");

test("an extra parser or lexer state, a missing count or a large WASM fails the size check", () => {
	const source = readFileSync(join(root, "src/parser.c"), "utf8");
	const bytes = LIMITS["WASM bytes"];
	assert.equal(checkSize(source, bytes).ok, true);
	for (const changed of [
		source.replace(/#define STATE_COUNT \d+/, `#define STATE_COUNT ${LIMITS["parser states"] + 1}`),
		source.replace(/#define LARGE_STATE_COUNT \d+/, `#define LARGE_STATE_COUNT ${LIMITS["large states"] + 1}`),
		source.replace("case 0:", "case 342:\n    case 0:"),
		source.replace("#define STATE_COUNT", "#define OTHER"),
		source.replace("ts_lex(", "other("),
	]) assert.equal(checkSize(changed, bytes).ok, false);
	assert.equal(checkSize(source, bytes + 1).ok, false);
});

function nativeRun() {
	writeNativeInputs(rows.map((row) => row.template), inputs);
	return runNativeDump(library, inputs);
}

test("the native check passes on templates with and without a parse error", () => {
	assert.deepEqual(nativeMatchesWasm(rows, library, parser).different, []);
	assert.deepEqual(readNativeDump(nativeRun(), rows.length).map((row) => row.error), [false, false, true, true]);
});

test("a native run that cannot read all of its input fails", () => {
	writeNativeInputs(rows.map((row) => row.template), inputs);
	truncateSync(inputs, statSync(inputs).size - 3);
	const run = runNativeDump(library, inputs);
	assert.match(run.stdout, /^# end 2 1$/m);
	assert.throws(() => readNativeDump(run, rows.length), /exited with 1/);
});

test("native output that is cut off after the first template fails", () => {
	const run = nativeRun();
	const stdout = run.stdout.slice(0, run.stdout.indexOf("# 1\n"));
	assert.throws(() => readNativeDump({ ...run, stdout }, rows.length), /printed 1 of 4 trees/);
});

test("native output that is cut off inside a tree fails", () => {
	const run = nativeRun();
	const stdout = run.stdout.slice(0, run.stdout.indexOf("# end 3"));
	assert.throws(() => readNativeDump({ ...run, stdout }, rows.length), /printed 3 of 4 trees/);
});

test("a native run stopped by a signal fails with its output whole", () => {
	assert.throws(() => readNativeDump({ ...nativeRun(), status: null, signal: "SIGKILL" }, rows.length), /stopped by SIGKILL/);
});

test("a native run with a failing exit code fails with its output whole", () => {
	assert.throws(() => readNativeDump({ ...nativeRun(), status: 1 }, rows.length), /exited with 1/);
});

test("a field of an unnamed node that the native build names differently fails the native check", () => {
	const variant = join(scratch, "field-control");
	rmSync(variant, { recursive: true, force: true });
	cpSync(join(root, "src"), join(variant, "src"), { recursive: true });
	const parserC = readFileSync(join(variant, "src/parser.c"), "utf8");
	assert.ok(parserC.includes('[field_operator] = "operator"'));
	writeFileSync(join(variant, "src/parser.c"), parserC.replace('[field_operator] = "operator"', '[field_operator] = "operation"'));
	execFileSync(cli, ["build", "-o", join(variant, "angular.so"), variant], { stdio: "ignore" });
	assert.deepEqual(nativeMatchesWasm(rows, join(variant, "angular.so"), parser).different, ["control/0"]);
});

test("a recorded error flag that is not the tree's fails the tree check with the right hash", () => {
	const [[set, templates]] = readSets("templates");
	const [[, trees]] = readSets("trees");
	const few = [[set, templates.slice(0, 5)]];
	assert.equal(treeGate(parser, few, [[set, trees.slice(0, 5)]]).ok, true);
	const flipped = trees.slice(0, 5).map((tree, index) => (index ? tree : { ...tree, error: !tree.error }));
	const { ok, different } = treeGate(parser, few, [[set, flipped]]);
	assert.equal(ok, false);
	assert.deepEqual(different, [`wrong recorded error flag ${templates[0].id}`]);
});

test("a scanner that ends an interpolation only where the parser expects its end fails the interpolation check", async () => {
	assert.deepEqual(unfinishedInterpolationsStayLocal(parser).different, []);
	const variant = join(scratch, "interpolation-end-control");
	rmSync(variant, { recursive: true, force: true });
	cpSync(join(root, "src"), join(variant, "src"), { recursive: true });
	const expression = readFileSync(join(variant, "src/expression.h"), "utf8");
	const end = "(valid_symbols[EXPR_END] || !scanner->in_backticks)";
	assert.ok(expression.includes(end));
	writeFileSync(join(variant, "src/expression.h"), expression.replace(end, "valid_symbols[EXPR_END]"));
	execFileSync(cli, ["build", "--wasm", "-o", join(variant, "angular.wasm"), variant], { stdio: "ignore" });
	assert.equal(unfinishedInterpolationsStayLocal(await parserFor(join(variant, "angular.wasm"))).ok, false);
});

test("a scanner that gives no token for a keyword where a value starts fails the keyword check", async () => {
	assert.deepEqual(keywordsStayInTheirExpression(parser).different, []);
	const variant = join(scratch, "keyword-prefix-control");
	rmSync(variant, { recursive: true, force: true });
	cpSync(join(root, "src"), join(variant, "src"), { recursive: true });
	const expression = readFileSync(join(variant, "src/expression.h"), "utf8");
	const keyword = "scanner->name_follows = true;\n      lexer->result_symbol = INVALID_EXPRESSION_CHARACTER;\n      return true;";
	assert.ok(expression.includes(keyword));
	writeFileSync(join(variant, "src/expression.h"), expression.replace(keyword, "return false;"));
	execFileSync(cli, ["build", "--wasm", "-o", join(variant, "angular.wasm"), variant], { stdio: "ignore" });
	assert.equal(keywordsStayInTheirExpression(await parserFor(join(variant, "angular.wasm"))).ok, false);
});

test("a scanner that gives a parser that recovers no end of its interpolation fails the check of tokens after an operand", async () => {
	assert.deepEqual(tokensAfterAnOperandStayInTheirInterpolation(parser).different, []);
	const variant = join(scratch, "interpolation-recovery-control");
	rmSync(variant, { recursive: true, force: true });
	cpSync(join(root, "src"), join(variant, "src"), { recursive: true });
	const scanner = readFileSync(join(variant, "src/scanner.c"), "utf8");
	const recovery = "if (in_error_recovery && in_interpolation(scanner)) {";
	assert.ok(scanner.includes(recovery));
	writeFileSync(join(variant, "src/scanner.c"), scanner.replace(recovery, "if (false) {"));
	execFileSync(cli, ["build", "--wasm", "-o", join(variant, "angular.wasm"), variant], { stdio: "ignore" });
	assert.equal(tokensAfterAnOperandStayInTheirInterpolation(await parserFor(join(variant, "angular.wasm"))).ok, false);
});

test("a scanner that gives no token for the start of an operand where the parser takes none fails the check of names before an expression", async () => {
	assert.deepEqual(namesBeforeAnExpressionKeepTheExpression(parser).different, []);
	const variant = join(scratch, "operand-token-control");
	rmSync(variant, { recursive: true, force: true });
	cpSync(join(root, "src"), join(variant, "src"), { recursive: true });
	const expression = readFileSync(join(variant, "src/expression.h"), "utf8");
	const operand = "operand_is_token(Scanner *scanner) { return in_interpolation(scanner); }";
	assert.ok(expression.includes(operand));
	writeFileSync(join(variant, "src/expression.h"), expression.replace(operand, "operand_is_token(Scanner *scanner) { return false; }"));
	execFileSync(cli, ["build", "--wasm", "-o", join(variant, "angular.wasm"), variant], { stdio: "ignore" });
	assert.equal(namesBeforeAnExpressionKeepTheExpression(await parserFor(join(variant, "angular.wasm"))).ok, false);
});

test("a scanner that puts an empty name after a keyword that stands before an operand fails the check of names before an expression", async () => {
	const variant = join(scratch, "keyword-operand-control");
	rmSync(variant, { recursive: true, force: true });
	cpSync(join(root, "src"), join(variant, "src"), { recursive: true });
	const expression = readFileSync(join(variant, "src/expression.h"), "utf8");
	const operand = "if (operand_is_token(scanner) && (is_id_start(c)";
	assert.ok(expression.includes(operand));
	writeFileSync(join(variant, "src/expression.h"), expression.replace(operand, "if (false && (is_id_start(c)"));
	execFileSync(cli, ["build", "--wasm", "-o", join(variant, "angular.wasm"), variant], { stdio: "ignore" });
	const { ok, different } = namesBeforeAnExpressionKeepTheExpression(await parserFor(join(variant, "angular.wasm")));
	assert.equal(ok, false);
	assert.ok(different.every((line) => /^"\{\{ (var|let|as|if|else|in|instanceof)\b/.test(line)));
});
