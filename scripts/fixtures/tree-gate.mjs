// Usage: node scripts/fixtures/tree-gate.mjs [--write] [--wasm <file>] [--show <id>]
// Parses every template of test/fixtures/templates with a fresh WASM build of this checkout and
// compares the full tree with test/fixtures/trees: the root error flag and the sha256 of the dump of
// every node, named and unnamed, with its field, type, range and flags.
//
//   --write        record the trees of this build
//   --wasm <file>  compare another build
//   --show <id>    print the dump of one template
import { buildWasm, dump, parserFor, readSets, templates, treeRow, writeSets } from "./lib.mjs";

// One line per set and the ids that differ. A tree that has an error on both sides and a different
// recovery counts as `err->err`.
export function treeGate(parser) {
	const recorded = new Map(readSets("trees").flatMap(([, trees]) => trees).map((tree) => [tree.id, tree]));
	const lines = [];
	const different = [];
	let total = 0;
	for (const [set, rows] of readSets("templates")) {
		const counts = {};
		for (const row of rows) {
			const now = treeRow(parser, row);
			const before = recorded.get(row.id);
			const kind = before?.sha256 === now.sha256 ? "same" : !before ? "no recorded tree" : `${before.error ? "err" : "clean"}->${now.error ? "err" : "clean"}`;
			counts[kind] = (counts[kind] ?? 0) + 1;
			if (kind !== "same") different.push(`${kind} ${row.id}`);
		}
		total += rows.length;
		lines.push(`  ${set}: ${Object.entries(counts).map(([kind, count]) => `${count} ${kind}`).join(", ")}`);
	}
	return { ok: different.length === 0, summary: `${total - different.length} of ${total} trees match test/fixtures/trees`, lines, different };
}

if (import.meta.main) {
	const flag = (name) => process.argv.includes(name) && (process.argv[process.argv.indexOf(name) + 1] ?? true);
	const parser = await parserFor(flag("--wasm") || buildWasm());
	if (flag("--show")) {
		const row = templates().find(({ id }) => id === flag("--show"));
		console.log(dump(parser.parse(row.template)));
	} else if (flag("--write")) {
		writeSets("trees", readSets("templates").map(([set, rows]) => [set, rows.map((row) => treeRow(parser, row))]));
	} else {
		const { ok, summary, lines, different } = treeGate(parser);
		console.log([...lines, ...different.filter((line) => !line.startsWith("err->err")), summary].join("\n"));
		process.exit(ok ? 0 : 1);
	}
}
