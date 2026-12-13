// Usage: node scripts/fixtures/build-corpus.mjs
// Writes what follows from test/fixtures/templates and this checkout's grammar:
//   test/corpus/angular/<set>.txt        a small set of corpus tests, see `select`
//   test/fixtures/known-differences.md   every template Angular and the grammar give different verdicts on
//   test/fixtures/coverage.md            per construct tag, the templates, tests and differences
import { execFileSync } from "node:child_process";
import { mkdirSync, readdirSync, rmSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { HtmlParser } from "@angular/compiler";
import { buildNative, buildWasm, cli, parserFor, readSets, root, scratch, typeOf, walk, write } from "./lib.mjs";

const corpus = join(root, "test/corpus/angular");

// How Angular and the grammar read one template. The grammar rejects a template with an error in
// the tree or with an erroneous_end_tag, a named node that sets no error flag.
const VERDICTS = {
	"both accept": { test: ":cst" },
	"both reject": { test: ":error" },
	"both reject, the grammar with an erroneous_end_tag": {},
	"Angular accepts, the grammar gives an error": { differs: true },
	"Angular accepts, the tree holds an erroneous_end_tag": { differs: true },
	"Angular rejects, the grammar gives no error": { differs: true },
};

function verdictOf(angularAccepts, error, strayEndTag) {
	if (angularAccepts) return error ? "Angular accepts, the grammar gives an error" : strayEndTag ? "Angular accepts, the tree holds an erroneous_end_tag" : "both accept";
	return error ? "both reject" : strayEndTag ? "both reject, the grammar with an erroneous_end_tag" : "Angular rejects, the grammar gives no error";
}

// The first error of a tree, as the node that is missing or the parent that holds the ERROR node.
function firstError(tree) {
	let found = null;
	walk(tree, (node) => {
		if (found) return;
		if (node.isMissing) found = `MISSING ${typeOf(node)} in ${node.parent?.type ?? "the root"}`;
		else if (node.isError) found = `ERROR in ${node.parent?.type ?? "the root"}`;
	});
	return found ?? "an error flag with no ERROR or MISSING node";
}

// Whether Angular's lexer reads an interpolation in text that no "}}" ends on past the end of its
// line: an interpolation token without its end, with more text on a later line.
function unclosedPastItsLine(template) {
	const nodes = new HtmlParser().parse(template, "template.html", { tokenizeExpansionForms: true }).rootNodes;
	for (const node of nodes) {
		if (node.tokens?.some(({ parts }) => parts.length === 2 && parts[0] === "{{" && /[\n\r]\s*\S/.test(parts[1]))) return true;
		nodes.push(...(node.children ?? []), ...(node.cases?.flatMap((icuCase) => icuCase.expression) ?? []));
	}
	return false;
}

// The differences the grammar leaves on purpose, each with its reason as the cause.
const NAMED_CAUSES = [
	[({ template, angular }) => angular.errors === 0 && /ngNonBindable/.test(template), "An expression in an `ngNonBindable` element. The grammar does not track `ngNonBindable`, so it reads the attributes and text inside as bindings"],
	[({ angular }) => /^Unknown entity/.test(angular.first ?? ""), "A character reference with a name Angular does not know. The grammar holds no table of the names"],
	[({ angular }) => /Reference does not have a name|Variable does not have a name|is not allowed in (reference|variable) names/.test(angular.first ?? ""), "A reference or variable name that Angular rejects after parsing, in `parseReference` and `parseVariable`. The grammar reads it as a plain attribute, as Angular does in `ngNonBindable` and in the elements it drops"],
	[({ template }) => unclosedPastItsLine(template), "An interpolation that no `}}` ends. Angular reads the text up to the next tag as the interpolation and reports the first `}` of a block in it. The grammar ends that text at the end of the line, so the lines below keep their blocks and elements while the interpolation is unfinished"],
];
const namedCause = (row) => NAMED_CAUSES.find(([applies]) => applies(row))?.[1];

// Angular's message without the names, numbers and source text that differ from template to template.
const messageKind = (message) =>
	(message ?? "the compiler throws")
		.replace(/ in \[[\s\S]*\] in /, " in […] in ")
		.replace(/@\d+:\d+/, "")
		.replace(/"[^"]*"/g, "“…”")
		.replace(/'[^']*'/g, "‘…’")
		.replace(/\[[^\]]*\]/g, "[…]")
		.replace(/<[^>]*>/g, "<…>")
		.replace(/\(@[^)]*\)/g, "(…)")
		.replace(/(Unexpected token|Unexpected character|Unexpected closing tag|Unknown entity|Missing expected|Unexpected end of expression:|Unexpected private identifier:|Lexer Error:[^[]*?) .*$/s, "$1 …")
		.replace(/\d+/g, "N")
		.split("\n")[0]
		.slice(0, 160);

export async function analyze() {
	const parser = await parserFor(buildWasm());
	const analyzed = [];
	for (const [set, rows] of readSets("templates")) {
		for (const row of rows) {
			const tree = parser.parse(row.template);
			let elements = new Set();
			const parents = [];
			let nodes = 0;
			let strayEndTag = false;
			walk(tree, (node, field, depth) => {
				nodes++;
				parents.length = depth;
				if (depth) elements.add(`edge ${parents[depth - 1]} > ${field ? `${field}: ` : ""}${typeOf(node)}`);
				if (!node.isNamed) elements.add(`token ${typeOf(node)}`);
				if (node.type === "erroneous_end_tag") strayEndTag = true;
				parents.push(node.type);
			});
			const verdict = verdictOf(row.angular.errors === 0, tree.rootNode.hasError, strayEndTag);
			const cause = !VERDICTS[verdict].differs ? null : (namedCause(row) ?? (row.angular.errors === 0 ? (tree.rootNode.hasError ? firstError(tree) : "erroneous_end_tag") : messageKind(row.angular.first)));
			for (const tag of row.constructs) elements.add(`tag ${tag}`);
			if (verdict === "both reject") elements = row.constructs.map((tag) => `rejected ${tag}`);
			else if (verdict !== "both accept") elements = [];
			analyzed.push({ set, row, verdict, cause, nodes, elements: [...elements] });
			tree.delete();
		}
	}
	return analyzed;
}

// A corpus test holds its input between the header and a `---` line, so a template with a line that
// starts like either one stays out.
const fitsCorpus = ({ row }) => !/^(={3,}|-{3,})/m.test(row.template);

// Every template of these sets gets a test when the two sides give the same verdict, whatever it
// adds to the subset: each pins a tree or a verdict that a review found wrong.
const PINNED = new Set(["probes-review-regressions"]);

// Picks templates greedily until every element that some candidate has is in one picked template.
// The elements of a template both sides accept are its (parent type, field, child type) edges, its
// unnamed token types and its construct tags. The elements of a template both sides reject are its
// construct tags, so a tag gets a rejected example too. Each round takes the template with the most
// new elements per tree node, and the shorter one on a tie.
export function select(analyzed) {
	const candidates = analyzed
		.filter((item) => VERDICTS[item.verdict].test && fitsCorpus(item))
		.sort((a, b) => a.row.template.length - b.row.template.length || (a.row.id < b.row.id ? -1 : 1));
	const picked = candidates.filter(({ set }) => PINNED.has(set));
	const covered = new Set(picked.flatMap(({ elements }) => elements));
	const bound = candidates.map(({ elements, nodes }) => elements.length / (nodes + 8));
	for (;;) {
		let best = -1;
		let bestGain = 0;
		for (const [index, { elements, nodes }] of candidates.entries()) {
			if (bound[index] <= bestGain) continue;
			bound[index] = elements.filter((element) => !covered.has(element)).length / (nodes + 8);
			if (bound[index] > bestGain) [best, bestGain] = [index, bound[index]];
		}
		if (best < 0) break;
		picked.push(candidates[best]);
		for (const element of candidates[best].elements) covered.add(element);
	}
	const uncovered = new Set(analyzed.flatMap(({ elements }) => elements).filter((element) => !covered.has(element)));
	return { picked, covered, uncovered: [...uncovered].sort() };
}

// The CLI's own rendering of each tree, which is what a `:cst` test compares.
function cstOf(templates) {
	const library = buildNative();
	const dir = join(scratch, "corpus-inputs");
	rmSync(dir, { recursive: true, force: true });
	mkdirSync(dir, { recursive: true });
	const paths = templates.map((template, index) => {
		const path = join(dir, `${index}.html`);
		writeFileSync(path, template);
		return path;
	});
	writeFileSync(join(dir, "paths.txt"), paths.join("\n"));
	const output = execFileSync(cli, ["parse", "--cst", "-l", library, "--lang-name", "angular", "--paths", join(dir, "paths.txt")], { encoding: "utf8", maxBuffer: 1 << 28, stdio: ["ignore", "pipe", "ignore"] });
	const trees = output.replace(/\x1b\[[0-9;]*m/g, "").split(/^(?=\d+:\d+ +- \d+:\d+ +document$)/m);
	if (trees.length !== templates.length) throw new Error(`${trees.length} trees for ${templates.length} templates`);
	return trees;
}

function corpusFiles(picked) {
	const accepted = picked.filter(({ verdict }) => verdict === "both accept");
	const trees = new Map(cstOf(accepted.map(({ row }) => row.template)).map((tree, index) => [accepted[index].row.id, tree]));
	const files = new Map();
	for (const { set, row, verdict } of [...picked].sort((a, b) => (a.row.id < b.row.id ? -1 : 1))) {
		const test = `===\n${row.id}\n${VERDICTS[verdict].test}\n===\n${row.template}\n---\n\n${trees.get(row.id) ?? ""}\n`;
		files.set(`${set}.txt`, (files.get(`${set}.txt`) ?? "") + test);
	}
	return files;
}

const table = (header, rows) => [`| ${header.join(" | ")} |`, `|${header.map((_, index) => (index ? "---:" : "---")).join("|")}|`, ...rows.map((row) => `| ${row.join(" | ")} |`)].join("\n");
const code = (text) => `\`${JSON.stringify(text).slice(1, -1).replaceAll("`", "\\u0060").replaceAll("|", "\\u007c")}\``;

function knownDifferences(analyzed) {
	const different = analyzed.filter(({ verdict }) => VERDICTS[verdict].differs);
	const groups = new Map();
	for (const item of different) {
		const key = `${item.verdict}\n${item.cause}`;
		groups.set(key, [...(groups.get(key) ?? []), item]);
	}
	const sorted = [...groups].sort(([a, x], [b, y]) => (a.split("\n")[0] === b.split("\n")[0] ? y.length - x.length || (a < b ? -1 : 1) : a < b ? -1 : 1));
	const lines = [
		"# Known differences from Angular",
		"",
		"Generated by `scripts/fixtures/build-corpus.mjs`. Don't edit it.",
		"",
		`Angular and the grammar give different verdicts on ${different.length} of the ${analyzed.length} templates in \`test/fixtures/templates\`. Angular's verdict is \`parseTemplate\` of \`@angular/compiler\`: it accepts a template when it reports no error. The grammar accepts one when its tree has no error and no \`erroneous_end_tag\`. None of these templates has a corpus test.`,
		"",
		table(["Difference", "Templates"], Object.keys(VERDICTS).filter((verdict) => VERDICTS[verdict].differs).map((verdict) => [verdict, different.filter((item) => item.verdict === verdict).length])),
		"",
		"A cause is Angular's first error message without its names, numbers and source text. Where Angular accepts the template, the cause is the first error in the grammar's tree. A cause that the grammar leaves on purpose says why instead. Each line gives the template id, the template cut at 100 characters, and Angular's first error message.",
	];
	let section = "";
	for (const [key, items] of sorted) {
		const [verdict, cause] = key.split("\n");
		if (verdict !== section) lines.push("", `## ${verdict}`);
		section = verdict;
		lines.push("", `### ${cause} (${items.length})`, "");
		for (const { row } of items) lines.push(`- \`${row.id}\` ${code(row.template.slice(0, 100))}${row.angular.first ? ` ${code(row.angular.first.slice(0, 200))}` : ""}`);
	}
	return `${lines.join("\n")}\n`;
}

function coverage(analyzed, { picked, covered, uncovered }) {
	const tags = [...new Set(analyzed.flatMap(({ row }) => row.constructs))].sort();
	const count = (items, tag, test) => items.filter((item) => item.row.constructs.includes(tag) && test(item)).length;
	const kinds = (prefix) => [[...covered].filter((element) => element.startsWith(prefix)).length, uncovered.filter((element) => element.startsWith(prefix)).length];
	const untested = tags.filter((tag) => !picked.some(({ row }) => row.constructs.includes(tag)));
	const lines = [
		"# Coverage of the corpus subset",
		"",
		"Generated by `scripts/fixtures/build-corpus.mjs`. Don't edit it.",
		"",
		`\`test/corpus/angular\` holds ${picked.length} of the ${analyzed.length} templates: ${picked.filter(({ verdict }) => verdict === "both accept").length} \`:cst\` tests and ${picked.filter(({ verdict }) => verdict === "both reject").length} \`:error\` tests.`,
		"",
		table(["Verdict", "Templates"], Object.keys(VERDICTS).map((verdict) => [verdict, analyzed.filter((item) => item.verdict === verdict).length])),
		"",
		"The subset keeps every element below that a template can show in a test. An element without a test appears only in templates that hold a line starting with `===` or `---`. A construct tag without a test appears only in templates that differ from Angular.",
		"",
		table(
			["Element", "In the subset", "Without a test"],
			[
				["(parent type, field, child type) edges of trees both accept", ...kinds("edge ")],
				["Unnamed token types of trees both accept", ...kinds("token ")],
				["Construct tags of templates both accept", ...kinds("tag ")],
				["Construct tags of templates both reject", ...kinds("rejected ")],
				["Construct tags of all templates", tags.length - untested.length, untested.length],
			],
		),
		...(uncovered.length + untested.length ? ["", "Without a test:", "", ...[...uncovered, ...untested.map((tag) => `tag ${tag}, in no template both sides give the same verdict`)].map((element) => `- ${code(element)}`)] : []),
		"",
		"## Construct tags",
		"",
		table(
			["Tag", "Templates", "`:cst` tests", "`:error` tests", "Differ from Angular"],
			tags.map((tag) => [
				`\`${tag}\``,
				count(analyzed, tag, () => true),
				count(picked, tag, ({ verdict }) => verdict === "both accept"),
				count(picked, tag, ({ verdict }) => verdict === "both reject"),
				count(analyzed, tag, ({ verdict }) => VERDICTS[verdict].differs),
			]),
		),
	];
	return `${lines.join("\n")}\n`;
}

// Every generated file, as path under the repository root to content.
export async function generated() {
	const analyzed = await analyze();
	const selection = select(analyzed);
	const files = new Map([...corpusFiles(selection.picked)].map(([name, content]) => [`test/corpus/angular/${name}`, content]));
	files.set("test/fixtures/known-differences.md", knownDifferences(analyzed));
	files.set("test/fixtures/coverage.md", coverage(analyzed, selection));
	return files;
}

if (import.meta.main) {
	const files = await generated();
	mkdirSync(corpus, { recursive: true });
	for (const name of readdirSync(corpus)) if (!files.has(`test/corpus/angular/${name}`)) rmSync(join(corpus, name));
	for (const [path, content] of files) write(join(root, path), content);
	const bytes = [...files].filter(([path]) => path.startsWith("test/corpus/")).reduce((sum, [, content]) => sum + Buffer.byteLength(content), 0);
	console.log(`test/corpus/angular: ${bytes} bytes in ${[...files.keys()].filter((path) => path.startsWith("test/corpus/")).length} files`);
}
