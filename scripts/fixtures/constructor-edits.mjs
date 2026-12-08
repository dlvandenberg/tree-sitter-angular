// The 2,880 edit rows that insert, delete or retype a `constructor` child on a tag stack whose
// serialized size sits byte by byte around the scanner's 1,024-byte buffer. A `constructor` child
// closes its div, li, p or foreignObject parent, and under a foreignObject its record takes one more
// byte. The size model follows serialize() in src/scanner.c. The rows are generated, not stored,
// because they take 12 MB as text.
const BUFFER = 1024;
const MAX_NAME_DISTANCE = 132;
const KNOWN = new Set(["div", "li", "ul", "p", "span", "b", "i", "em", "svg", "br"]);
const PAYLOAD = "zq<br>x<i>y</i>";
const CONSTRUCTOR = ["constructor", true];

function varintLength(value) {
	let length = 1;
	for (; value > 0x7f; value >>= 7) length++;
	return length;
}

// The bytes a stack of [name, no_namespace] entries takes when no buffer limits it.
function serializedSize(stack) {
	let size = 2 + varintLength(stack.length << 8);
	for (const [index, [name, noNamespace]] of stack.entries()) {
		const repeats = stack.slice(Math.max(0, index - MAX_NAME_DISTANCE), index).some(([earlier]) => earlier === name);
		const record = KNOWN.has(name) || repeats ? 1 : 2 + 2 * (name.length > 255) + name.length;
		size += record + noNamespace;
	}
	return size;
}

// Open tags whose records take `budget` bytes: the opening text, the end tags of the top two, and the stack.
const fillers = {
	names(budget) {
		if (budget < 40) return null;
		const lengths = [0, 1, 2].map(() => Math.floor(budget / 4) - 2);
		lengths.push(budget - lengths.reduce((sum, length) => sum + length + 2, 0) - 2);
		const names = lengths.map((length, index) => `f${index}-${"abcdefghij".repeat(30)}`.slice(0, length));
		if (names.some((name, index) => name.length !== lengths[index] || name.length > 255)) return null;
		return [names.map((name) => `<${name}>`).join(""), `</${names[3]}></${names[2]}>`, names.map((name) => [name, false])];
	},
	spans: (budget) => ["<span>".repeat(budget), "</span></span>", Array(budget).fill(["span", false])],
	same: (budget) => ["<x-r>".repeat(Math.max(0, budget - 4)), "</x-r></x-r>", Array(Math.max(0, budget - 4)).fill(["x-r", false])],
};

// The filler that makes `above` on top of it serialize to BUFFER + delta bytes.
function place(kind, above, delta, from = 0) {
	for (let budget = from; budget < BUFFER + 64; budget++) {
		const filler = fillers[kind](budget);
		if (filler && serializedSize([...filler[2], ...above]) === BUFFER + delta) return filler;
	}
	throw new Error(`no ${kind} filler for ${delta}`);
}

// parent: the tags opened around it, their stack entries, and the end tags after the parent.
const CONTEXTS = {
	div: ["", [], ""],
	li: ["<ul>", [["ul", false]], "</ul>"],
	p: ["", [], ""],
	foreignObject: ["<svg>", [["svg", false]], "</svg>"],
};

// name, the parent's content before the edit, the text that goes, the text that replaces it.
const OPERATIONS = [
	["insert-start", PAYLOAD, "zq", "<constructor>zq"],
	["insert-element", PAYLOAD, PAYLOAD, `<constructor>${PAYLOAD}</constructor>`],
	["delete-start", `<constructor>${PAYLOAD}</constructor>`, "<constructor>", ""],
	["delete-element", `<constructor>${PAYLOAD}</constructor>`, `<constructor>${PAYLOAD}</constructor>`, ""],
	["retype-case", `<constructor>${PAYLOAD}</constructor>`, "<constructor>", "<Constructor>"],
	["retype-upper", `<Constructor>${PAYLOAD}</constructor>`, "<Constructor>", "<CONSTRUCTOR>"],
	["retype-plural", `<constructor>${PAYLOAD}</constructor>`, "<constructor>", "<constructors>"],
	["retype-typed", `<constructo>${PAYLOAD}</constructor>`, "<constructo>", "<constructor>"],
	["retype-prefix", `<constructor>${PAYLOAD}</constructor>`, "<constructor>", "<x:constructor>"],
	["retype-svg-prefix", `<constructor>${PAYLOAD}</constructor>`, "<constructor>", "<svg:constructor>"],
	["retype-proto", `<constructor>${PAYLOAD}</constructor>`, "<constructor>", "<__proto__>"],
];

const signed = (delta) => (delta < 0 ? `${delta}` : `+${delta}`);

export function constructorEdits() {
	const rows = [];
	// The edit, and its reverse when the new text is the first of its kind in the result.
	function add(label, template, from, to) {
		const start = template.indexOf(from);
		const row = (name, text, gone, insert) => rows.push({
			id: `edit/round-11-constructor/${String(rows.length + 1).padStart(4, "0")}`,
			origin: `scripts/fixtures/constructor-edits.mjs#${name}`,
			template: text,
			start,
			end: start + gone.length,
			insert,
		});
		row(label, template, from, to);
		const after = template.slice(0, start) + to + template.slice(start + from.length);
		if (to && after.indexOf(to) === start) row(`${label} reverse`, after, to, from);
	}

	for (const kind of ["names", "spans", "same"]) {
		for (const [parent, [contextOpen, contextStack, contextClose]] of Object.entries(CONTEXTS)) {
			for (const delta of [-3, -2, -1, 0, 1, 2, 12, 13, 14, 15, 16]) {
				const [open, close] = place(kind, [...contextStack, CONSTRUCTOR], delta);
				for (const [name, inner, from, to] of OPERATIONS) {
					add(`${kind} ${parent} ${signed(delta)} ${name}`, `${open}${contextOpen}<${parent}>${inner}</${parent}><em>w</em>${contextClose}${close}tail`, from, to);
				}
			}
		}
	}

	// A second constructor `distance` levels above the first, next to the largest distance a record holds.
	for (const bottom of ["plain", "names"]) {
		for (const distance of [MAX_NAME_DISTANCE - 1, MAX_NAME_DISTANCE, MAX_NAME_DISTANCE + 1, MAX_NAME_DISTANCE + 2]) {
			for (const delta of bottom === "plain" ? [null] : [-1, 0, 1, 2]) {
				const spans = Array(distance - 1).fill(["span", false]);
				const head = delta === null ? "" : place("names", [CONSTRUCTOR, ...spans, CONSTRUCTOR], delta, 40)[0];
				const before = `${head}<div><constructor>${"<span>".repeat(distance - 1)}`;
				const after = "<em>w</em></span></span></constructor>tail";
				const nested = `${before}<b><constructor>${PAYLOAD}</constructor></b>${after}`;
				const label = `distance ${bottom} ${distance} ${delta === null ? "" : signed(delta)}`;
				add(`${label} insert`, `${before}<b>${PAYLOAD}</b>${after}`, "zq", "<constructor>zq");
				add(`${label} retype-case`, nested, "<b><constructor>", "<b><Constructor>");
				add(`${label} retype-first`, nested, "<div><constructor>", "<div><Constructor>");
				add(`${label} delete-span`, nested, "<span><span>", "<span>");
				add(`${label} insert-span`, nested, "<span><span>", "<span><span><span>");
				add(`${label} same-name-x`, `${head}<x-r>${"<span>".repeat(distance - 1)}<x-r>${PAYLOAD}</x-r></span></span></x-r>tail`, "<span><span>", "<span>");
			}
		}
	}
	return rows;
}
