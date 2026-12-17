// Usage: native-dump <library> <language function> <inputs>
// Parses every template of <inputs> with the native build and prints the full tree of each one in
// the format of `dump` in lib.mjs, so the two builds can be compared row by row.
//
// <inputs> holds one record per template: the count of UTF-16 code units as four little-endian
// bytes, then the code units, little-endian. Template N is printed as
//
//   # N
//   one row per node
//   # end N <root error flag>
//
// Exits 1 when it cannot load the library or read a whole record, so a caller can tell a parse with
// errors, which exits 0, from a run that did not parse everything.
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <tree_sitter/api.h>

static void fail(const char *what, const char *detail) {
	fprintf(stderr, "native-dump: %s %s\n", what, detail);
	exit(1);
}

// A type as JSON.stringify prints it.
static void print_quoted(const char *text) {
	putchar('"');
	for (const unsigned char *c = (const unsigned char *)text; *c; c++) {
		if (*c == '"' || *c == '\\') printf("\\%c", *c);
		else if (*c == '\n') fputs("\\n", stdout);
		else if (*c == '\r') fputs("\\r", stdout);
		else if (*c == '\t') fputs("\\t", stdout);
		else if (*c == '\b') fputs("\\b", stdout);
		else if (*c == '\f') fputs("\\f", stdout);
		else if (*c < 0x20) printf("\\u%04x", *c);
		else putchar(*c);
	}
	putchar('"');
}

static void print_tree(TSTree *tree) {
	TSTreeCursor cursor = ts_tree_cursor_new(ts_tree_root_node(tree));
	unsigned depth = 0;
	for (;;) {
		TSNode node = ts_tree_cursor_current_node(&cursor);
		const char *field = ts_tree_cursor_current_field_name(&cursor);
		printf("%u %s:", depth, field ? field : "");
		if (ts_node_is_named(node)) fputs(ts_node_type(node), stdout);
		else print_quoted(ts_node_type(node));
		printf(" %u-%u %s%s%s%s\n", ts_node_start_byte(node) / 2, ts_node_end_byte(node) / 2,
			ts_node_is_missing(node) ? "M" : "", ts_node_is_error(node) ? "E" : "",
			ts_node_is_extra(node) ? "X" : "", ts_node_has_error(node) ? "h" : "");
		if (ts_tree_cursor_goto_first_child(&cursor)) {
			depth++;
			continue;
		}
		while (!ts_tree_cursor_goto_next_sibling(&cursor)) {
			if (!ts_tree_cursor_goto_parent(&cursor)) {
				ts_tree_cursor_delete(&cursor);
				return;
			}
			depth--;
		}
	}
}

int main(int argc, char **argv) {
	if (argc != 4) fail("usage:", "native-dump <library> <language function> <inputs>");
	void *library = dlopen(argv[1], RTLD_NOW);
	if (!library) fail("cannot load", dlerror());
	const TSLanguage *(*language)(void) = (const TSLanguage *(*)(void))dlsym(library, argv[2]);
	if (!language) fail("no function", argv[2]);
	TSParser *parser = ts_parser_new();
	if (!ts_parser_set_language(parser, language())) fail("the runtime cannot use", argv[1]);
	FILE *inputs = fopen(argv[3], "rb");
	if (!inputs) fail("cannot read", argv[3]);

	unsigned char header[4];
	size_t got;
	for (unsigned index = 0; (got = fread(header, 1, 4, inputs)) > 0; index++) {
		if (got != 4) fail("a record is cut off in", argv[3]);
		uint32_t bytes = 2 * (header[0] | header[1] << 8 | header[2] << 16 | (uint32_t)header[3] << 24);
		char *text = malloc(bytes + 1);
		if (!text || fread(text, 1, bytes, inputs) != bytes) fail("a record is cut off in", argv[3]);
		TSTree *tree = ts_parser_parse_string_encoding(parser, NULL, text, bytes, TSInputEncodingUTF16LE);
		if (!tree) fail("no tree for a record of", argv[3]);
		printf("# %u\n", index);
		print_tree(tree);
		printf("# end %u %d\n", index, ts_node_has_error(ts_tree_root_node(tree)));
		ts_tree_delete(tree);
		free(text);
	}
	if (ferror(inputs) || fflush(stdout) || ferror(stdout)) fail("an input or output error on", argv[3]);
	return 0;
}
