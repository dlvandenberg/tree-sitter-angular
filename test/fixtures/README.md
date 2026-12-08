# Fixtures

One set of Angular templates that this grammar and the editor extensions built on it test against.

| Path | Holds |
|---|---|
| `templates/<set>.jsonl` | The templates, one per line. |
| `trees/<set>.jsonl` | The tree this grammar gives each template: `id`, the root's `error` flag, and the `sha256` of the full tree. |
| `edits.jsonl` | Edits for the incremental parse check. `scripts/fixtures/constructor-edits.mjs` generates 2,880 more. |
| `known-differences.md` | Every template Angular and the grammar read differently. Generated. |
| `coverage.md` | What the tests in `test/corpus/angular` cover. Generated. |
| `../corpus/angular/<set>.txt` | A small set of corpus tests picked from the templates. Generated. |

## Check a change

```sh
npm ci --prefix scripts/fixtures
node scripts/fixtures/check.mjs
```

`check.mjs` builds the grammar and prints one line for each check:

- `tree-sitter generate` leaves `src/` unchanged.
- Every corpus test passes.
- Every template has a unique id and text, a construct tag, and the verdict Angular gives it today. No fixture file is over 5 MB.
- Every tree matches `trees/`.
- The native build and the WASM build print the same `parse --cst` text for every template.
- The generated files are what `build-corpus.mjs` writes.
- Every edit, parsed incrementally, gives the tree of a fresh parse.

The edit check takes about three minutes.

The tree check compares full trees. A full tree lists every node, named and unnamed, with its field, type, range, and its missing, error, extra and has-error flags. The output of `tree-sitter parse` leaves out the unnamed tokens and some error flags.

When a change is meant to alter trees, look at what changed, then record the new trees:

```sh
node scripts/fixtures/tree-gate.mjs                 # the ids whose tree changed
node scripts/fixtures/tree-gate.mjs --show <id>     # the full tree of one template
node scripts/fixtures/tree-gate.mjs --write         # record the trees of this build
node scripts/fixtures/build-corpus.mjs              # regenerate the corpus tests and both reports
```

`tree-gate.mjs --wasm <file>` compares the trees of another build with `trees/`. `tree-gate.mjs --against <file>` groups what this build's trees have more or less of than the trees of the build in `<file>`, one line per kind of difference.

## Add templates

```sh
node scripts/fixtures/build-manifest.mjs jsonl:<file>
node scripts/fixtures/build-corpus.mjs
```

`build-manifest.mjs` takes any number of sources, and its header lists the kinds. It skips a template whose exact text is already there and adds the new origin to that template's `also` list. It adds its own construct tags to the ones a source gives, fills in Angular's verdict where a source leaves it out, and records the tree of each new template. Existing rows and trees stay as they are.

## A template

```json
{"id": "harness/args-conditional-pipe",
 "source": "harness",
 "origin": "scratch/perf-neon/inputs/harness/args-conditional-pipe.html",
 "constructs": ["context/interpolation", "expr/call", "expr/conditional", "expr/identifier",
                "expr/parenthesized", "expr/pipe", "interpolation/text"],
 "template": "{{ f(a ? (b | p) : c) }}\n",
 "angular": {"errors": 0, "first": null}}
```

| Field | Meaning |
|---|---|
| `id` | Stable and unique: `<source prefix>/<file or set>/<index or name>`. |
| `source` | One of `angular-spec`, `corpus`, `harness`, `shape`, `probe`, `matrix`, `extension`, `edit`. |
| `origin` | Where the template came from: a path in this repository or in the extension's, a path in the Angular repository with its line, or the file a probe was first written to, outside any repository. |
| `also` | The other origins that gave the same text. |
| `constructs` | The Angular and HTML constructs in the template. `coverage.md` lists every tag. |
| `template` | The exact text. JSON escapes NUL and the other control characters. |
| `angular` | `parseTemplate` of `@angular/compiler` 22.3.2 with options `{}`. `errors` is the error count, or `-1` when the compiler throws. `first` is the first error message, or `null`. |
| `helper`, `options` | On `angular-spec` templates: the test helper the text came from, and the parser options the spec passed. The verdict uses `{}` whatever `options` says. |

Each distinct text has one line. A set is one file, and a template stays in the set it was added to. Every file stays under 5 MB.

## An edit

```json
{"id": "edit/r3x-edits2/0001",
 "origin": "scratch/r11i-edit-tools/r3x-edits2.mjs#1",
 "template": "{{ tag`a ${b}` }}",
 "start": 3, "end": 6, "insert": "f()"}
```

The edit replaces the text from `start` to `end` with `insert`. Both are indexes into the template as a JavaScript string.

## Corpus tests

`build-corpus.mjs` gives a template a test only when Angular and the grammar agree on it.

- Angular accepts it and the tree has no error: a `:cst` test, which compares every node, unnamed tokens and ranges included.
- Angular rejects it and the tree has an error: an `:error` test.

It picks a small set that still shows every (parent type, field, child type) edge, every unnamed token type and every construct tag of the full set. `coverage.md` gives the counts.

## Probe collectors

`scripts/fixtures/probes/all.py` and `matrices.py` collected the `probe/r11` and `matrix` templates from the files they were first written to. Those files are outside this repository, and the templates are already in `templates/`. The scripts stay as the record of how each list was read.
