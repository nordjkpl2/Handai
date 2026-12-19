// Go to Definition (F12) and Go to Declaration for .hn files. Runs only when asked: no cost while typing.
const vscode = require('vscode');
const fs = require('fs');
const path = require('path');
const { execFile } = require('child_process');
const { index, lookup, findInC, usings, usedPath, fromUsed } = require('./symbols');

// Names from C: let the C compiler expand the file's #include lines and say which header has them.
async function inHeaders(document, name) {
    const includes = document.getText().match(/^[ \t]*#[ \t]*include[^\n]*/gm);
    if (!includes) return [];
    const dir = document.uri.scheme === 'file' ? path.dirname(document.uri.fsPath) : process.cwd();
    const output = await new Promise((done) => {
        const clang = execFile(process.env.CC || 'clang', ['-E', '-dD', '-x', 'c', '-'],
            { cwd: dir, maxBuffer: 64 << 20 }, (error, stdout) => done(stdout || ''));
        clang.stdin.on('error', () => {});
        clang.stdin.end(includes.join('\n') + '\n');
    });
    const hit = findInC(output, name);
    if (!hit) return [];
    return [new vscode.Location(vscode.Uri.file(path.resolve(dir, hit.file)), new vscode.Position(hit.line, hit.column))];
}

// A used file as it is now: the editor's copy if it is open (unsaved changes count), else the disk's.
function read(file) {
    const open = vscode.workspace.textDocuments.find((d) => d.uri.scheme === 'file' && path.relative(d.uri.fsPath, file) === '');
    if (open) return open.getText();
    try {
        return fs.readFileSync(file, 'utf8').replace(/^\uFEFF/, '');
    } catch {
        return undefined;
    }
}

async function find(document, position, wantDeclaration) {
    const text = document.getText();
    const here = document.offsetAt(position);
    const file = document.uri.scheme === 'file' ? document.uri.fsPath : undefined;
    // on the name in `using "x.hn"`: open that file
    const using = file && usings(text).find((u) => u.start <= here && here <= u.end);
    if (using) {
        const used = usedPath(file, using.name);
        return used && fs.existsSync(used) ? [new vscode.Location(vscode.Uri.file(used), new vscode.Position(0, 0))] : [];
    }
    const word = document.getWordRangeAtPosition(position, /[A-Za-z_]\w*/);
    if (!word) return [];
    const others = file ? fromUsed(file, text, read) : [];
    const found = lookup(index(text), document.offsetAt(word.start), wantDeclaration, others);
    if (found === null) return [];
    const name = document.getText(word);
    if (!found.length) return inHeaders(document, name);
    return Promise.all(found.map(async (at) => {
        const target = typeof at === 'number' ? document : await vscode.workspace.openTextDocument(vscode.Uri.file(at.file));
        const o = typeof at === 'number' ? at : at.o;
        return new vscode.Location(target.uri, new vscode.Range(target.positionAt(o), target.positionAt(o + name.length)));
    }));
}

exports.activate = (context) => {
    try { require('./icontheme').build(context); } catch (e) { console.error(e); }
    context.subscriptions.push(
        vscode.languages.registerDefinitionProvider('handainan', {
            provideDefinition: (document, position) => find(document, position, false),
        }),
        vscode.languages.registerDeclarationProvider('handainan', {
            provideDeclaration: (document, position) => find(document, position, true),
        }));
};
