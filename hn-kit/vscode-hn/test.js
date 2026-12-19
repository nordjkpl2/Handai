// node hn-kit/vscode-hn/test.js
// In each case «x» marks a use, and ‹x› the place(s) F12 (or Go to Declaration) must reach.
const fs = require('fs');
const path = require('path');
const { index, lookup, findInC, usings, fromUsed } = require('./symbols');

let failed = 0;
function check(label, marked, wantDeclaration) {
    let source = '';
    let use;
    const targets = [];
    for (const c of marked) {
        if (c === '«') use = source.length;
        else if (c === '‹') targets.push(source.length);
        else if (c !== '»' && c !== '›') source += c;
    }
    const got = lookup(index(source), use, wantDeclaration);
    if (JSON.stringify(got) !== JSON.stringify(targets)) {
        failed++;
        console.log(`FAIL ${label}: got ${JSON.stringify(got)}, want ${JSON.stringify(targets)}`);
    }
}

check('function', 'using <std>\nint ‹f›(){\n print("x")\n return 0\n}\nint main(){\n «f»()\n}');
check('after a using of a file', 'using<std>"a.hn"\nint ‹f›() { return 0 }\nint main(){ «f»()\n print(it//s)\n}');
check('function declared later', 'int main(){ «g»() }\nvoid ‹g›() {}');
check('definition over prototype', 'int add(int, int);\nint main(){ «add»(1,2) }\nint ‹add›(int a, int b){ return a }');
check('declaration is the prototype', 'int ‹add›(int, int);\nint main(){ «add»(1,2) }\nint add(int a, int b){ return a }', true);
check('extern "C"', 'extern "C" size_t ‹strlen›(const char* s)\nint main(){ «strlen»("a") }');
check('extern block', 'extern "C" {\n void ‹hit›(int c);\n}\nint main(){ «hit»(1) }');
check('parameter', 'int f(int ‹a›, int b) {\n return «a» + b\n}');
check('inferred variable', 'int main(){\n ‹x› = 5\n x = x + 1\n print("{}", «x»)\n}');
check('inner scope', 'int x = 1\nint main(){\n int ‹x› = 2\n «x»++\n}');
check('sibling scope is hidden', 'int ‹x› = 1\nvoid f(){ int x = 2 }\nvoid g(){ «x»++ }');
check('for variable', 'int main(){\n for (int ‹i› = 0; i < 3; i++) print("{}", «i»)\n}');
check('for each', 'void f(int[] xs){\n for (‹v› : xs) print("{}", «v»)\n}');
check('several declarators', 'int main(){\n int a = 1, ‹b› = 2\n «b»++\n}');
check('slice', 'int main(){\n int a[4] = {0}\n int[] ‹s› = a\n print("{}", «s»[0])\n}');
check('method', 'struct P {\n int x\n int ‹get›() { return x }\n}\nint main(){ P p = {0}\n p.«get»() }');
check('field inside a method', 'int x = 0\nstruct P {\n int ‹x›\n void set(int v) { «x» = v }\n}');
check('parameter of a method', 'struct P {\n int x\n void set(int ‹v›) { x = «v» }\n}');
check('local named like a field', 'struct P { int n }\nint main(){\n ‹n› = 1\n «n»++\n}');
check('auto variable', 'int main(){\n auto ‹y› = 2\n «y»++\n}');
check('owned variable', 'int main(){\n ‹p› = owned(1)\n *«p» = 2\n}');
check('struct name', 'struct ‹Point› { int x; int y; }\nint main(){ «Point» p = {1, 2} }');
check('field', 'struct A { int x }\nstruct B {\n int ‹x›\n}\nint main(){ B b = {1}\n b.«x»++ }');
check('field chain', 'struct P { int ‹x›; }\nstruct R {\n P min\n P max\n}\nstruct Q { int x; }\nint f(R r) { return r.max.«x» }');
check('field through pointer and typedef', 'typedef struct { int ‹w›; } Size;\nstruct O { int w; };\nvoid f(Size* s) { s->«w» = 1 }');
check('field of inferred', 'struct P { int ‹x›; }\nstruct Q { int x; }\nint main(){\n z = (P){9}\n z.«x»++ }');
check('typedef struct once', 'typedef struct ‹Node› {\n int val;\n struct Node* next;\n} Node;\nint main(){ «Node» n }');
check('function pointer typedef', 'typedef int (*‹BinOp›)(int, int)\nint f(«BinOp» g) { return g(1, 2) }');
check('function pointer variable', 'int add(int a, int b) { return a }\nint main(){\n int (*‹f›)(int, int) = add\n «f»(1, 2)\n}');
check('enum constant', 'enum Color { RED, GREEN = 5, ‹BLUE› }\nint main(){ c = «BLUE» }');
check('macro', '#define ‹TWICE›(x) ((x) * 2)\nint main(){ «TWICE»(1) }');
check('global', 'int ‹total› = 0\nvoid f() { «total»++ }');
check('after a bare return', 'void f() {\n return\n ‹y› = 1\n «y»++\n}');
check('on its own definition', 'void ‹«f»›() {}');
check('unquoted print', 'using <std>\nvoid ‹f›() {}\nvoid g() {\n print(it\'s // {{ (a} )\n «f»()\n}');
check('name in unquoted print', 'using <std>\n‹nome› = 1\nprint(oi {«nome»}\\n)');

check('reference', 'struct P { int x }\nvoid f(P* v){\n P &‹r› = v[0]\n «r».x = 1\n}');
check('inferred reference', 'int main(){\n int a[2] = {0}\n auto &‹r› = a[0]\n «r»++\n}');
check('field through a reference', 'struct P { int ‹x› }\nstruct Q { int x }\nvoid f(P* v){\n P &r = v[0]\n r.«x» = 1\n}');
check('static method', 'struct P {\n int x\n static int ‹made›() { return 1 }\n}\nint main(){ P.«made»() }');
check('after defer', 'void ‹f›() {}\nvoid g() {\n defer «f»()\n}');
check('unquoted print after defer', 'using <std>\nvoid ‹f›() {}\nvoid g() {\n defer print(it\'s } done)\n «f»()\n}');
check('declaration after a defer block', 'void g() {\n defer { }\n ‹y› = 1\n «y»++\n}');
check('declaration in an if', 'int f(){ return 1 }\nvoid g() {\n if (int ‹v› = f(); v > 0) «v»++\n}');

// Across files: `files` are marked the same way; `main.hn` holds the «use», the ‹targets› may be anywhere.
function across(label, files, wantDeclaration) {
    const sources = {};
    let use;
    const targets = [];
    for (const [name, marked] of Object.entries(files)) {
        const file = path.resolve('/p', name);
        let source = '';
        for (const c of marked) {
            if (c === '«') use = source.length;
            else if (c === '‹') targets.push(name === 'main.hn' ? source.length : { file, o: source.length });
            else if (c !== '»' && c !== '›') source += c;
        }
        sources[file] = source;
    }
    const main = path.resolve('/p', 'main.hn');
    const others = fromUsed(main, sources[main], (f) => sources[f]);
    const got = lookup(index(sources[main]), use, wantDeclaration, others);
    if (JSON.stringify(got) !== JSON.stringify(targets)) {
        failed++;
        console.log(`FAIL ${label}: got ${JSON.stringify(got)}, want ${JSON.stringify(targets)}`);
    }
}

across('function of a used file', { 'main.hn': 'using<std>"a.hn"\nint main(){ «f»() }', 'a.hn': 'int ‹f›() { return 0 }' });
across('used by a used file, no extension', {
    'main.hn': 'using "lib/a"\nint main(){ «g»() }', 'lib/a.hn': 'using "b.hn"', 'lib/b.hn': 'void ‹g›() {}' });
across('files that use each other', { 'main.hn': 'using "a.hn"\nint main(){ «f»() }', 'a.hn': 'using "main.hn"\nvoid ‹f›() {}' });
across('prototype here, definition there', { 'main.hn': 'using "a.hn"\nvoid f(void);\nint main(){ «f»() }', 'a.hn': 'void ‹f›(void) {}' });
across('static of another file is not seen', { 'main.hn': 'using "a.hn"\nint main(){ «f»() }', 'a.hn': 'static void f() {}' });
across('static of this file wins', { 'main.hn': 'using "a.hn"\nstatic void ‹f›() {}\nint main(){ «f»() }', 'a.hn': 'void f() {}' });
across('global assigned from here', { 'main.hn': 'using "a.hn"\nint main(){\n total = 1\n «total»++ }', 'a.hn': 'int ‹total› = 0' });
across('assignment of a global', { 'main.hn': 'using "a.hn"\nint main(){\n «total» = 1 }', 'a.hn': 'int ‹total› = 0' });
across('local wins over a used global', { 'main.hn': 'using "a.hn"\nint main(){\n int ‹n› = 1\n «n»++ }', 'a.hn': 'int n = 0' });
across('struct of a used file', { 'main.hn': 'using "a.hn"\nint main(){ «P» p = {1} }', 'a.hn': 'struct ‹P› { int x }' });
across('field of a used struct', {
    'main.hn': 'using "a.hn"\nint main(){ P p = {1}\n p.«x»++ }', 'a.hn': 'struct Q { int x }\nstruct P { int ‹x› }' });
across('method of a used struct', { 'main.hn': 'using "a.hn"\nint main(){ p = make()\n p.«get»() }',
    'a.hn': 'struct P { int x\n int ‹get›() { return x } }\nP make() { return P{1} }' });
const named = usings('using<std>"a.hn" "b" // "c"\n/* using "d" */\n').map((u) => u.name).join();
if (named !== 'a.hn,b') {
    failed++;
    console.log(`FAIL usings: ${named}`);
}

const header = '# 1 "<stdin>"\n# 1 "C:\\\\inc\\\\stdio.h" 1\n#define EOF (-1)\nstatic int helper(void) {\n  puts("{");\n}\nint puts(const char *s);\ntypedef struct _f FILE;\n';
for (const [name, line] of [['EOF', 0], ['puts', 4], ['FILE', 5]]) {
    const hit = findInC(header, name);
    if (!hit || hit.line !== line || hit.file !== 'C:\\inc\\stdio.h') {
        failed++;
        console.log(`FAIL header ${name}: ${JSON.stringify(hit)}`);
    }
}

// Half-typed code must never throw or hang: every prefix of every .hn in the repo.
const root = path.join(__dirname, '..', '..', 'hn-test-suite');
for (const dir of ['examples', 'examples/reject', 'tests/run', 'tests/run/mod', 'tests/fail'])
    for (const f of fs.readdirSync(path.join(root, dir)).filter((f) => f.endsWith('.hn'))) {
        const source = fs.readFileSync(path.join(root, dir, f), 'utf8');
        for (let n = 0; n <= source.length; n += 3) index(source.slice(0, n));
    }

// Icon theme copy: base paths re-pointed from theme/, our icons added, base untouched.
{
    const { merge } = require('./icontheme');
    const base = { iconDefinitions: { a: { iconPath: 'i/a.svg' } }, folderNames: { src: 'a' } };
    const baseFile = path.join(__dirname, '..', 'other-theme', 'icons.json');
    const m = merge(base, baseFile);
    const ok = m.iconDefinitions.a.iconPath === '../../other-theme/i/a.svg' && m.folderNames.handai === '_hn_folder' && m.folderNames['hn-kit'] === '_hn_kit' && m.folderNames['hn-test-suite'] === '_hn_test' && m.folderNames['terminal-hn'] === '_hn_terminal'
        && m.folderNames.src === 'a' && m.fileExtensions.hn === '_hn_file' && base.iconDefinitions.a.iconPath === 'i/a.svg';
    if (!ok) { console.log('icon theme merge:', JSON.stringify(m)); failed++; }
}

console.log(failed ? `${failed} failed` : 'all passed');
process.exit(failed ? 1 : 0);
