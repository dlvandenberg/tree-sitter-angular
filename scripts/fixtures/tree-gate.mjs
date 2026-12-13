// Usage: node scripts/fixtures/tree-gate.mjs [--write] [--wasm <file>] [--show <id>] [--against <file>]
// Parses every template of test/fixtures/templates with a fresh WASM build of this checkout and
// compares the full tree with test/fixtures/trees: the root error flag and the sha256 of the dump of
// every node, named and unnamed, with its field, type, range and flags.
//
//   --write        record the trees of this build
//   --wasm <file>  compare another build
//   --show <id>    print the dump of one template
//   --against <file>  group what the build has more or less of than the build in <file>
import { buildWasm, dump, parserFor, readSets, templates, treeRow, typeOf, walk, writeSets } from "./lib.mjs";

// One line per set and the ids that differ. A tree that has an error on both sides and a different
// recovery counts as `err->err`. A recorded error flag must be the tree's, whatever the hash says.
export function treeGate(parser, templates = readSets("templates"), trees = readSets("trees")) {
	const recorded = new Map(trees.flatMap(([, rows]) => rows).map((tree) => [tree.id, tree]));
	const lines = [];
	const different = [];
	let total = 0;
	for (const [set, rows] of templates) {
		const counts = {};
		for (const row of rows) {
			const now = treeRow(parser, row);
			const before = recorded.get(row.id);
			const kind = !before ? "no recorded tree" : before.sha256 !== now.sha256 ? `${before.error ? "err" : "clean"}->${now.error ? "err" : "clean"}` : before.error !== now.error ? "wrong recorded error flag" : "same";
			counts[kind] = (counts[kind] ?? 0) + 1;
			if (kind !== "same") different.push(`${kind} ${row.id}`);
		}
		total += rows.length;
		lines.push(`  ${set}: ${Object.entries(counts).map(([kind, count]) => `${count} ${kind}`).join(", ")}`);
	}
	return { ok: different.length === 0, summary: `${total - different.length} of ${total} trees match the hash and the error flag in test/fixtures/trees`, lines, different };
}

// How often each (parent type, field, type, flags) node occurs in the tree of a template.
function nodeCounts(parser, template) {
	const tree = parser.parse(template);
	const counts = new Map();
	const parents = [];
	walk(tree, (node, field, depth) => {
		parents.length = depth;
		const flags = (node.isMissing ? " MISSING" : "") + (node.isExtra ? " extra" : "") + (node.hasError ? " hasError" : "");
		const key = `${parents[depth - 1] ?? "^"} > ${field ? `${field}:` : ""}${typeOf(node)}${flags}`;
		counts.set(key, (counts.get(key) ?? 0) + 1);
		parents.push(node.type);
	});
	tree.delete();
	return counts;
}

// One line per kind of difference between two builds: the nodes `parser` has more of (+) or fewer
// of (-) than `other`, how many templates differ that way, and one of them.
export function families(parser, other) {
	const kinds = new Map();
	for (const { id, template } of templates()) {
		const [now, before] = [nodeCounts(parser, template), nodeCounts(other, template)];
		const changed = [...new Set([...now.keys(), ...before.keys()])]
			.filter((key) => now.get(key) !== before.get(key))
			.map((key) => `${(now.get(key) ?? 0) > (before.get(key) ?? 0) ? "+" : "-"}${key}`)
			.sort();
		if (!changed.length) continue;
		const kind = kinds.get(changed.join("  ")) ?? { count: 0, example: id };
		kinds.set(changed.join("  "), { ...kind, count: kind.count + 1 });
	}
	return [...kinds].sort(([, a], [, b]) => b.count - a.count).map(([kind, { count, example }]) => `${count} | ${kind.slice(0, 220)} | ${example}`);
}

if (import.meta.main) {
	const flag = (name) => process.argv.includes(name) && (process.argv[process.argv.indexOf(name) + 1] ?? true);
	const parser = await parserFor(flag("--wasm") || buildWasm());
	if (flag("--against")) {
		console.log(families(parser, await parserFor(flag("--against"))).join("\n"));
	} else if (flag("--show")) {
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
