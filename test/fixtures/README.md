# Fixtures

One set of Angular templates that this grammar and the editor extensions built on it test against.

`angular-spec` includes examples extracted from the [Angular 22.3.2 tests](https://github.com/angular/angular/tree/a16abcc45717019eeac3dbac099ed79a5fc5847d/packages).
Each row records the source file and line. The [Angular MIT license](LICENSE.angular) covers those examples, including copies in the generated corpus.

`ng-new.html` is the template that `ng new` of Angular CLI 22.3.0 writes for an application without routing. The [Angular CLI MIT license](LICENSE.angular-cli) covers it.

| Path | Holds |
|---|---|
| `templates/<set>.jsonl` | The templates, one per line. |
| `trees/<set>.jsonl` | The tree this grammar gives each template: `id`, the root's `error` flag, and the `sha256` of the full tree. |
| `edits.jsonl` | Edits for the incremental parse check. `scripts/fixtures/constructor-edits.mjs` generates 2,880 more. |
| `ng-new.html` | A template of the size and shape of a real one, for the checks of unfinished interpolations, of keywords typed where an expression starts, of tokens typed after an operand and of names typed before an expression. |
| `known-differences.md` | Every template Angular and the grammar give different verdicts on. Generated. |
| `coverage.md` | What the tests in `test/corpus/angular` cover. Generated. |
| `../corpus/angular/<set>.txt` | A small set of corpus tests picked from the templates. Generated. |

## Check a change

```sh
npm ci --ignore-scripts
npm ci --prefix scripts/fixtures
node scripts/fixtures/check.mjs
```

`check.mjs` builds the grammar and prints one line for each check:

- `tree-sitter generate` in a temporary directory reproduces the files in `src/`.
- The generated parser stays within 1,343 parser states, 2 large states and 342 lexer states. The WASM build must fit in 228 KiB.
- Every corpus test passes.
- Every template has a unique id and text, a construct tag, and the verdict Angular gives it today. No fixture file is over 5 MB.
- Every tree matches `trees/`, by its hash and by its error flag.
- The native build and the WASM build give the same full tree for every template.
- `{{ }}` and `{{ a. }}`, each inserted as a line of its own before each line of `ng-new.html` where Angular reads it as an interpolation, leave no ERROR node over half of the template.
- Each word that Angular's expression lexer reads as a keyword, put in place of a name that starts an expression in `ng-new.html`, alone and before the `.` that follows the name, leaves every node outside that expression as it was. The check first adds an expression in each other place that holds one to the template.
- `a b`, `i"key" | translate`, `a 'k'`, `a 1`, `a; b`, `a)` and `a, b`, each put in place of the expression of an interpolation in `ng-new.html`, with and without spaces inside the braces, leave the interpolation an interpolation and every node outside it as it was. The check first adds an interpolation in an attribute value to the template.
- A name put right before the expression of an interpolation in `ng-new.html`, with and without a space after it, leaves the interpolation an interpolation, every node outside it as it was, and every named node of the expression with its type and its range. The check first adds an interpolation that starts with a string and ends with a pipe, in text and in an attribute value, to the template.
- The tests in `check.test.mjs` pass. Each one breaks something a check must catch.
- The generated files are what `build-corpus.mjs` writes.
- Every edit, parsed incrementally, gives the tree of a fresh parse.

The edit check takes about three minutes.

The native check compiles `scripts/fixtures/native-dump.c` with `cc` against the tree-sitter runtime that `pkg-config` finds. That runtime must be the release of `web-tree-sitter` in `scripts/fixtures/package.json`. The check fails when the native run stops early or prints fewer trees than there are templates.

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
 "origin": "harness/args-conditional-pipe",
 "constructs": ["context/interpolation", "expr/call", "expr/conditional", "expr/identifier",
                "expr/parenthesized", "expr/pipe", "interpolation/text"],
 "template": "{{ f(a ? (b | p) : c) }}\n",
 "angular": {"errors": 0, "first": null}}
```

| Field | Meaning |
|---|---|
| `id` | Stable and unique: `<source prefix>/<file or set>/<index or name>`. |
| `source` | One of `angular-spec`, `corpus`, `harness`, `shape`, `probe`, `matrix`, `extension`, `edit`. |
| `origin` | Where the template came from: a path in this repository or in the extension's, or a path in the Angular repository with its line. A template written for this set has the name it was collected under, which is its id unless another template with the same text came first. |
| `also` | The other origins that gave the same text. |
| `constructs` | The Angular and HTML constructs in the template. `coverage.md` lists every tag. |
| `template` | The exact text. JSON escapes NUL and the other control characters. |
| `angular` | `parseTemplate` of `@angular/compiler` 22.3.2 with options `{}`. `errors` is the error count, or `-1` when the compiler throws. `first` is the first error message, or `null`. |
| `helper`, `options` | On `angular-spec` templates: the test helper the text came from, and the parser options the spec passed. The verdict uses `{}` whatever `options` says. |

Each distinct text has one line. A set is one file, and a template stays in the set it was added to. Every file stays under 5 MB.

## An edit

```json
{"id": "edit/expressions/0001",
 "template": "{{ tag`a ${b}` }}",
 "start": 3, "end": 6, "insert": "f()"}
```

The edit replaces the text from `start` to `end` with `insert`. Both are indexes into the template as a JavaScript string.

## Corpus tests

`build-corpus.mjs` gives a template a test only when Angular and the grammar agree on it.

- Angular accepts it and the tree has no error: a `:cst` test, which compares every node, unnamed tokens and ranges included.
- Angular rejects it and the tree has an error: an `:error` test.

It picks a small set that still shows every (parent type, field, child type) edge, every unnamed token type and every construct tag of the full set. `coverage.md` gives the counts.

Every template of the set `probes-review-regressions` gets a test, whatever it adds to the small set. Each one pins a tree or a verdict that was wrong once.
