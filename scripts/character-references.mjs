// Usage: node scripts/character-references.mjs <@angular/compiler/fesm2022/compiler.mjs> grammar.js
//
// Rewrites the NAMED_REFERENCES table in grammar.js, between the lines that end in
// `<character-references>` and `</character-references>`, with the names that Angular's
// NAMED_ENTITIES map to each printable ASCII character. Rerunning with the same inputs changes nothing.
import { readFileSync, writeFileSync } from "node:fs";

const [compilerPath, grammarPath] = process.argv.slice(2);

const prefix = "const NAMED_ENTITIES = new Map(";
const line = readFileSync(compilerPath, "utf8").split("\n").find((text) => text.startsWith(prefix));
if (!line) throw new Error(`no NAMED_ENTITIES in ${compilerPath}`);
const entries = JSON.parse(line.slice(prefix.length, line.lastIndexOf(")")).replaceAll("'", '"'));

const quote = (text) => `'${text.replaceAll("\\", "\\\\").replaceAll("'", "\\'")}'`;
const rows = [];
for (let code = 0x21; code < 0x7f; code++) {
	const char = String.fromCharCode(code);
	const names = entries.filter(([, value]) => value === char).map(([name]) => name);
	if (names.length) rows.push(`  ${quote(char)}: [${names.map(quote).join(", ")}],`);
}

const grammar = readFileSync(grammarPath, "utf8");
const block = /(<character-references>\n)[\s\S]*?(^[^\n]*<\/character-references>)/m;
if (!block.test(grammar)) throw new Error(`no <character-references> markers in ${grammarPath}`);
writeFileSync(grammarPath, grammar.replace(block, (_, start, end) => `${start}${rows.join("\n")}\n${end}`));
console.log(`${rows.length} characters written to ${grammarPath}`);
