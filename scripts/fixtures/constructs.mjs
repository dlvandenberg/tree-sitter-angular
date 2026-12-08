import { typeOf, walk } from "./lib.mjs";

const VOID = new Set("area base br col embed hr img input link meta param source track wbr".split(" "));
const BLOCKS = new Set("if else for empty switch case default defer placeholder loading error let content boundary".split(" "));
const EXPRESSION_HOLDERS = new Set([
	"interpolation", "property_binding", "event_binding", "two_way_binding", "animation_binding", "structural_directive",
	"if_statement", "else_if_statement", "for_statement", "switch_statement", "case_statement", "defer_trigger", "let_statement",
	"content_statement", "icu_expression",
]);

// Tags a node type always carries.
const BY_TYPE = {
	element: "html/element",
	script_element: "html/raw-text",
	style_element: "html/raw-text",
	raw_text: "html/raw-text",
	self_closing_tag: "html/self-closing",
	erroneous_end_tag: "html/stray-end-tag",
	cdata: "html/cdata",
	doctype: "html/doctype",
	processing_instruction: "html/processing-instruction",
	text: "html/text",
	attribute_name: "attr/plain",
	quoted_attribute_value: "attr/quoted",
	property_binding: "binding/property",
	event_binding: "binding/event",
	two_way_binding: "binding/two-way",
	animation_binding: "binding/animation",
	class_binding: "binding/class",
	structural_directive: "binding/structural",
	'"bind-"': "binding/canonical",
	'"bind-@"': "binding/canonical",
	'"on-"': "binding/canonical",
	'"on-@"': "binding/canonical",
	'"bindon-"': "binding/canonical",
	if_statement: "control-flow/if",
	else_if_statement: "control-flow/else-if",
	else_statement: "control-flow/else",
	if_reference: "control-flow/if-alias",
	for_statement: "control-flow/for",
	for_reference: "control-flow/for-let",
	empty_statement: "control-flow/empty",
	switch_statement: "control-flow/switch",
	case_statement: "control-flow/case",
	default_statement: "control-flow/default",
	defer_statement: "defer/defer",
	prefetch_keyword: "defer/prefetch",
	hydrate_keyword: "defer/hydrate",
	placeholder_statement: "defer/placeholder",
	loading_statement: "defer/loading",
	placeholder_minimum: "defer/trigger-options",
	loading_condition: "defer/trigger-options",
	let_statement: "block/let",
	content_statement: "block/content",
	boundary_statement: "block/boundary",
	number: "expr/literal-number",
	string: "expr/literal-string",
	template_string: "expr/template-literal",
	tagged_template: "expr/tagged-template",
	regular_expression: "expr/regex",
	array: "expr/array",
	object: "expr/object",
	spread: "expr/spread",
	conditional_expression: "expr/logical",
	nullish_coalescing_expression: "expr/nullish",
	update_expression: "expr/update",
	ternary_expression: "expr/conditional",
	pipe_call: "expr/pipe",
	pipe_arguments: "expr/pipe-args",
	'"?."': "expr/safe-navigation",
	non_null_expression: "expr/non-null",
	bracket_expression: "expr/keyed-read",
	arrow_function: "expr/arrow-function",
	group: "expr/parenthesized",
	member_expression: "expr/member",
	'"typeof"': "expr/typeof",
	'"void"': "expr/void",
	'"in"': "expr/in",
	'"instanceof"': "expr/instanceof",
	'"**"': "expr/exponent",
	interpolation: "context/interpolation",
	icu_expression: "context/icu-switch",
	defer_trigger: "context/defer-trigger",
};
for (const type of ["if_statement", "else_if_statement", "for_statement", "switch_statement", "content_statement"]) BY_TYPE[`${type}+`] = "context/block-parameter";
for (const operator of ["+", "-", "*", "/", "%"]) BY_TYPE[`operator:"${operator}"`] = "expr/arithmetic";
for (const operator of ["==", "!=", "===", "!==", "<", ">", "<=", ">="]) BY_TYPE[`operator:"${operator}"`] = "expr/comparison";
for (const operator of ["+=", "-=", "*=", "/=", "%=", "**=", "&&=", "||=", "??="]) BY_TYPE[`"${operator}"`] = "expr/compound-assignment";

// Tags that depend on the node's text, its children or its ancestors.
const RULES = {
	comment: (node) => (node.text.startsWith("<!--") ? "html/comment" : "expr/comment"),
	tag_name(node) {
		const name = node.text.toLowerCase();
		return [
			VOID.has(name) && "html/void",
			["script", "style", "textarea", "title"].includes(name) && "html/raw-text",
			/^:?svg(:|$)/.test(name) && "html/svg",
			/^:?math(:|$)/.test(name) && "html/math",
			name.includes(":") && "html/namespace-prefix",
			name.includes("-") && "html/custom-element",
		];
	},
	element(node) {
		const start = node.children.find((child) => child.type === "start_tag");
		const name = start?.children.find((child) => child.type === "tag_name")?.text.toLowerCase();
		return start && !VOID.has(name) && !node.children.some((child) => child.type === "end_tag") && "html/implicit-close";
	},
	attribute_name: (node) => [/^i18n(-|$)/.test(node.text) && "binding/i18n", /^(#|ref-)/.test(node.text) && "binding/reference", /^let-/.test(node.text) && "binding/let"],
	attribute_value: (node, ancestors) => ancestors.at(-1) === "attribute" && "attr/unquoted",
	interpolation: (node, ancestors) => (ancestors.includes("attribute") ? ["attr/interpolation", "interpolation/attribute"] : "interpolation/text"),
	binding_name: (node) => [/^attr\./.test(node.text) && "binding/attribute", /^style(\.|$)/.test(node.text) && "binding/style", /^animate\./.test(node.text) && "binding/animate-enter-leave"],
	property_binding: (node) => node.children.some((child) => child.type === "=") && "context/property-binding",
	two_way_binding: (node) => node.children.some((child) => child.type === "=") && "context/property-binding",
	animation_binding: (node) => node.children.some((child) => child.type === "=") && "context/property-binding",
	event_binding: (node) => node.children.some((child) => child.type === "=") && "context/event-binding",
	structural_directive: (node) => node.children.some((child) => child.type === "=") && "context/structural",
	'";"': (node, ancestors) => ancestors.at(-1) === "event_binding" && "expr/sequence",
	icu_clause: (node) => (/select/.test(node.text) && !/ordinal/.test(node.text) ? "icu/select" : "icu/plural"),
	icu_expression: (node, ancestors) => ancestors.includes("icu_case") && "icu/nested",
	expression: (node, ancestors, field) => field === "track" && "control-flow/for-track",
	case_statement: (node) => node.childForFieldName("value") && "context/block-parameter",
	special_keyword(node, ancestors) {
		if (ancestors.at(-1) === "default_statement") return "control-flow/default-never";
		if (ancestors.at(-1) === "defer_trigger_condition") return { on: "defer/on", when: "defer/when" }[node.text];
	},
	object: (node, ancestors) => ancestors.includes("defer_trigger_condition") && "defer/trigger-options",
	error_statement: (node, ancestors, field, types) => (types.has("boundary_statement") ? "block/boundary" : "defer/error"),
	let_statement: () => "context/let-value",
	assignment_expression: (node, ancestors) => !["let_statement", "for_reference"].includes(ancestors.at(-1)) && "expr/assignment",
	call_expression: (node, ancestors) => ancestors.at(-1) !== "defer_trigger_condition" && "expr/call",
	identifier: (node, ancestors) => ancestors.at(-1) === "expression" && "expr/identifier",
	unary_operator: (node) => !["typeof", "void"].includes(node.text) && "expr/unary",
};

// Used only for a tree with an error, where the nodes of a construct may be missing.
const BY_TEXT = [
	[/@if\b/, "control-flow/if"],
	[/@else\s+if\b/, "control-flow/else-if"],
	[/@else\b/, "control-flow/else"],
	[/@for\b/, "control-flow/for"],
	[/@empty\b/, "control-flow/empty"],
	[/@switch\b/, "control-flow/switch"],
	[/@case\b/, "control-flow/case"],
	[/@default\b/, "control-flow/default"],
	[/@defer\b/, "defer/defer"],
	[/@placeholder\b/, "defer/placeholder"],
	[/@loading\b/, "defer/loading"],
	[/@let\b/, "block/let"],
	[/@content\b/, "block/content"],
	[/@boundary\b/, "block/boundary"],
	[/\{\{/, "context/interpolation"],
	[/\[[^\]\s]*\]\s*=/, "binding/property"],
	[/\([^)\s]*\)\s*=/, "binding/event"],
	[/\s\*[\w-]+/, "binding/structural"],
	[/<!--/, "html/comment"],
	[/<[a-zA-Z]/, "html/element"],
];

function ancestorTypes(node) {
	const types = [];
	for (let parent = node; parent; parent = parent.parent) types.push(parent.type);
	return types;
}

// The construct tags of a template, from its tree and its text.
export function constructs(tree, template) {
	const tags = new Set();
	const add = (found) => [found].flat().forEach((tag) => tag && tags.add(tag));
	const types = new Set();
	walk(tree, (node) => types.add(node.type));
	const ancestors = [];
	walk(tree, (node, field, depth) => {
		ancestors.length = depth;
		const type = typeOf(node);
		add(BY_TYPE[type]);
		if (node.childCount > 3) add(BY_TYPE[`${type}+`]);
		if (field === "operator") add(BY_TYPE[`operator:${type}`]);
		add(RULES[type]?.(node, ancestors, field, types));
		ancestors.push(node.type);
	});

	for (const { index } of template.matchAll(/&(#\d+|#x[0-9a-f]+|[a-z][a-z0-9]*);?/gi)) {
		const around = ancestorTypes(tree.rootNode.descendantForIndex(index));
		if (around.some((type) => EXPRESSION_HOLDERS.has(type))) tags.add("expr/character-reference");
		else if (around.includes("attribute")) tags.add("attr/character-reference");
		else tags.add("html/character-reference");
	}
	if (/&(#64|#x40|commat);/i.test(template)) tags.add("block/at-escape");
	for (const { index, 1: name } of template.matchAll(/@([a-zA-Z]\w*)/g)) {
		if (!BLOCKS.has(name) && ["text", "ERROR", "document"].includes(tree.rootNode.descendantForIndex(index).type)) tags.add("block/unknown");
	}
	if (template.includes("\0")) tags.add("char/nul");
	if (/[\x01-\x08\x0b\x0c\x0e-\x1f\x7f-\x9f]/.test(template)) tags.add("char/control");

	if (tree.rootNode.hasError) for (const [pattern, tag] of BY_TEXT) if (pattern.test(template)) tags.add(tag);
	if (!tags.size) tags.add("html/text");
	return [...tags].sort();
}
