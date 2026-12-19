// Icon theme "Handainan": a copy of the user's current icon theme plus the .hn file icon and the `handai` folder icon.
// VS Code gives folder icons only through a whole icon theme, so the base theme is copied, not replaced.
const vscode = (() => { try { return require('vscode'); } catch { return null; } })(); // null under test.js
const fs = require('fs');
const path = require('path');

const ID = 'handainan';
const out = path.join(__dirname, 'theme', 'icons.json');

// Base theme json + its folder, from the extension that contributes it.
function findTheme(id) {
    for (const ext of vscode.extensions.all) {
        const t = (ext.packageJSON.contributes?.iconThemes || []).find((t) => t.id === id);
        if (t) return path.join(ext.extensionPath, t.path);
    }
}

// Base json with its paths made relative to theme/icons.json, plus our icons. Pure, for test.js.
function merge(base, baseFile) {
    const rel = (p) => path.relative(path.dirname(out), path.resolve(path.dirname(baseFile), p)).split(path.sep).join('/');
    const t = JSON.parse(JSON.stringify(base));
    for (const d of Object.values(t.iconDefinitions || {})) if (d.iconPath) d.iconPath = rel(d.iconPath);
    for (const f of t.fonts || []) for (const s of f.src || []) s.path = rel(s.path);
    t.iconDefinitions = { ...t.iconDefinitions, _hn_file: { iconPath: '../icons/hn.svg' }, _hn_folder: { iconPath: '../icons/folder.svg' },
        _hn_kit: { iconPath: '../icons/folder-kit.svg' }, _hn_test: { iconPath: '../icons/folder-test.svg' },
        _hn_terminal: { iconPath: '../icons/folder-terminal.svg' }, _hn_vscode: { iconPath: '../icons/folder-vscode.svg' } };
    for (const k of ['folderNames', 'folderNamesExpanded']) t[k] = { ...t[k], handai: '_hn_folder', 'hn-kit': '_hn_kit', 'hn-test-suite': '_hn_test',
        'terminal-hn': '_hn_terminal', 'vscode-hn': '_hn_vscode' };
    t.fileExtensions = { ...t.fileExtensions, hn: '_hn_file' };
    if (t.light) t.light.fileExtensions = { ...t.light.fileExtensions, hn: '_hn_file' };
    return t;
}

function build(context) {
    const config = vscode.workspace.getConfiguration('workbench');
    const current = config.get('iconTheme');
    if (current && current !== ID) context.globalState.update('baseIconTheme', current);
    const baseId = context.globalState.get('baseIconTheme') || 'vs-seti';
    const file = findTheme(baseId);
    if (!file) return;
    const base = JSON.parse(fs.readFileSync(file, 'utf8').replace(/^\uFEFF/, ''));
    const text = JSON.stringify(merge(base, file));
    fs.mkdirSync(path.dirname(out), { recursive: true });
    if (!fs.existsSync(out) || fs.readFileSync(out, 'utf8') !== text) fs.writeFileSync(out, text);
    // first run only: switch to the copy once; the user can switch back in "File Icon Theme"
    if (current !== ID && !context.globalState.get('switched')) {
        context.globalState.update('switched', true);
        config.update('iconTheme', ID, vscode.ConfigurationTarget.Global);
    }
}

module.exports = { build, merge };
