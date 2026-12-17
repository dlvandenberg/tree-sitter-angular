// Usage: node scripts/fixtures/edit-gate.mjs
// Runs every row of test/fixtures/edits.jsonl and of constructor-edits.mjs. A row parses `template`,
// replaces the text from `start` to `end` with `insert`, reparses with the old tree, and passes when
// that tree has the same full dump as a fresh parse of the edited text.
import { join } from "node:path";
import { constructorEdits } from "./constructor-edits.mjs";
import { buildWasm, dump, fixtures, parserFor, readJsonl } from "./lib.mjs";

function point(text, index) {
	const before = text.slice(0, index);
	return { row: before.split("\n").length - 1, column: index - (before.lastIndexOf("\n") + 1) };
}

export function editGate(parser) {
	const rows = [...readJsonl(join(fixtures, "edits.jsonl")), ...constructorEdits()];
	const different = [];
	for (const { id, template, start, end, insert } of rows) {
		const edited = template.slice(0, start) + insert + template.slice(end);
		const old = parser.parse(template);
		old.edit({
			startIndex: start,
			oldEndIndex: end,
			newEndIndex: start + insert.length,
			startPosition: point(template, start),
			oldEndPosition: point(template, end),
			newEndPosition: point(edited, start + insert.length),
		});
		const incremental = parser.parse(edited, old);
		const fresh = parser.parse(edited);
		if (dump(incremental) !== dump(fresh)) different.push(id);
		for (const tree of [old, incremental, fresh]) tree.delete();
	}
	return { ok: different.length === 0, summary: `${rows.length - different.length} of ${rows.length} edits give the tree of a fresh parse`, different };
}

if (import.meta.main) {
	const { ok, summary, different } = editGate(await parserFor(buildWasm()));
	console.log([...different, summary].join("\n"));
	process.exit(ok ? 0 : 1);
}
