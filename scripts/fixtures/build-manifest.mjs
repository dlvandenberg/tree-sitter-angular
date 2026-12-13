// Usage: node scripts/fixtures/build-manifest.mjs [source...]
// Adds the templates of each source to test/fixtures/templates/<set>.jsonl, and the tree of each new
// template to test/fixtures/trees/<set>.jsonl. A template whose exact text the manifest already
// holds keeps its first id, and the new origin goes to its `also` list, so a second run with the same
// sources changes nothing. A new template gets the construct tags of constructs.mjs on top of the
// tags its source gives it, and Angular's verdict when its source gives none.
//
//   corpus:<dir>                       inputs of the corpus tests in <dir>/*.txt, set `corpus`
//   html:<source>:<id prefix>:<dir>    every .html file under <dir>, set <id prefix> with `-` for `/`
//   edits:<file>                       the text before and after each row of an edits.jsonl, set `edit`
//   jsonl:<file>                       rows already in the fixture format, set named by their `source`
//
// A path inside this repository is recorded as an origin relative to its root, and any other path as
// typed, so run it from the folder the origins should name.
import { readdirSync, readFileSync } from "node:fs";
import { basename, join, relative, resolve } from "node:path";
import { constructs } from "./constructs.mjs";
import { angularVerdict, buildWasm, parserFor, readJsonl, readSets, root, treeRow, writeSets } from "./lib.mjs";

function text(path) {
	const bytes = readFileSync(path);
	const decoded = bytes.toString("utf8");
	if (!Buffer.from(decoded).equals(bytes)) throw new Error(`${path} is not valid UTF-8`);
	return decoded;
}

// A path inside this repository is recorded relative to its root, any other path as typed.
function originOf(path) {
	const inside = relative(root, resolve(path));
	return inside.startsWith("..") ? path : inside;
}

// The tests of a corpus file as the CLI reads them: a header of two `===` lines around the name and
// its `:attribute` lines, a blank line, then the input up to the `---` line. A suffix after `===`
// marks the `---` line that ends the input.
export function corpusTests(path) {
	const parts = text(path).split(/^={3,}([^=\n][^\n]*)?\n((?:[^=\n][^\n]*\n)+)={3,}\1\n/m);
	const tests = [];
	for (let index = 1; index < parts.length; index += 3) {
		const divider = new RegExp(`\\n-{3,}${(parts[index] ?? "").replace(/[|\\{}()[\]^$+*?.]/g, "\\$&")}\\n`);
		const [name, ...attributes] = parts[index + 1].trimEnd().split("\n");
		tests.push({ name, attributes, input: parts[index + 2].split(divider)[0].replace(/^\n/, "") });
	}
	return tests;
}

const readers = {
	*corpus(dir) {
		for (const file of readdirSync(dir).filter((name) => name.endsWith(".txt")).sort()) {
			for (const [index, { name, input }] of corpusTests(join(dir, file)).entries()) {
				yield { set: "corpus", id: `corpus/${basename(file, ".txt")}/${String(index + 1).padStart(2, "0")}`, source: "corpus", origin: `${originOf(join(dir, file))}#${name}`, template: input };
			}
		}
	},
	*html(spec) {
		const [source, prefix, dir] = spec.split(":");
		for (const file of readdirSync(dir, { recursive: true }).filter((name) => name.endsWith(".html")).sort()) {
			yield { set: prefix.replaceAll("/", "-"), id: `${prefix}/${file.slice(0, -".html".length)}`, source, origin: originOf(join(dir, file)), template: text(join(dir, file)) };
		}
	},
	*edits(file) {
		for (const { id, template, start, end, insert } of readJsonl(file)) {
			const origin = `${originOf(file)}#${id}`;
			yield { set: "edit", id: `${id}/before`, source: "edit", origin, template };
			yield { set: "edit", id: `${id}/after`, source: "edit", origin, template: template.slice(0, start) + insert + template.slice(end) };
		}
	},
	jsonl: (file) => readJsonl(file).map((row) => ({ set: row.source, ...row })),
};

if (import.meta.main) {
	const sets = new Map(readSets("templates"));
	const rows = [...sets.values()].flat();
	const byTemplate = new Map(rows.map((row) => [row.template, row]));
	const ids = new Set(rows.map((row) => row.id));
	const added = new Set();
	for (const spec of process.argv.slice(2)) {
		const [kind, ...rest] = spec.split(":");
		const before = added.size;
		let seen = 0;
		for (const { set, ...incoming } of readers[kind](rest.join(":"))) {
			seen++;
			const first = byTemplate.get(incoming.template);
			if (first) {
				for (const origin of [incoming.origin, ...(incoming.also ?? [])]) {
					if (origin !== first.origin && !first.also?.includes(origin)) (first.also ??= []).push(origin);
				}
				continue;
			}
			if (ids.has(incoming.id)) throw new Error(`${spec}: id ${incoming.id} is already taken by another template`);
			ids.add(incoming.id);
			byTemplate.set(incoming.template, incoming);
			if (!sets.has(set)) sets.set(set, []);
			sets.get(set).push(incoming);
			added.add(incoming);
		}
		console.log(`${spec}: ${seen} templates, ${added.size - before} new`);
	}

	const parser = await parserFor(buildWasm());
	const known = new Map(readSets("trees").flatMap(([, trees]) => trees).map((tree) => [tree.id, tree]));
	const trees = new Map();
	for (const [set, templates] of sets) {
		trees.set(set, templates.map((row) => known.get(row.id) ?? treeRow(parser, row)));
		sets.set(set, templates.map((row) => {
			if (!added.has(row)) return row;
			const { id, source, origin, also, constructs: given = [], template, angular, ...rest } = row;
			const tree = parser.parse(template);
			const tags = [...new Set([...given, ...constructs(tree, template)])].sort();
			tree.delete();
			return { id, source, origin, ...(also && { also }), constructs: tags, template, angular: angular ?? angularVerdict(template), ...rest };
		}));
	}
	writeSets("templates", sets);
	writeSets("trees", trees);
	console.log(`${byTemplate.size} templates in ${sets.size} sets`);
}
