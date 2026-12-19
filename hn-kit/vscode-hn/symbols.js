// Finds where a name in a .hn file is declared or defined, also in the files it brings in with `using "x.hn"`.
// No VS Code dependency (see test.js). A tolerant scan, not the compiler's parser: it must work half typed.
const path = require('path');

const TOKEN = /\/\/[^\n]*|\/\*[\s\S]*?(?:\*\/|$)|"(?:\\.|[^"\\\n])*"?|'(?:\\.|[^'\\\n])*'?|^[ \t]*#(?:\\\r?\n|[^\n])*|^[ \t]*using[ \t]*[<"][^\n]*|[A-Za-z_]\w*|\d[\w.]*|->|\+\+|--|<<=|>>=|=>|&&|\|\||[-+*\/%&|^!<>=]=|\n|\S/gm;
const QUALIFIERS = new Set(['const', 'static', 'extern', 'export', 'volatile', 'inline', 'register', 'mut', 'take', 'checkfree', 'soa', 'align', 'vector', 'auto', 'constexpr']);
const BUILTIN = new Set(['void', 'char', 'short', 'int', 'long', 'float', 'double', 'signed', 'unsigned', '_Bool', 'bool']);
const STATEMENT = new Set(['return', 'if', 'else', 'while', 'for', 'do', 'switch', 'case', 'default', 'break', 'continue', 'goto', 'sizeof', 'spawn', 'scope', 'defer', '_Defer']);
const AGGREGATE = new Set(['struct', 'union', 'enum']);
const isName = (t) => t !== undefined && /^[A-Za-z_]/.test(t);

// Unquoted `print(hello {x})`: blank the text, keeping offsets and the `{...}` code, so that an apostrophe
// or `//` in it is not read as code.
const BARE = /((?:^|[{};):]|\belse\b|\bdo\b|\bdefer\b)[ \t]*print[ \t]*\()(?![ \t]*["\)\r\n])/gm;

function blankBare(text) {
    if (!/^[ \t]*using\b[^\n]*<std/m.test(text)) return text;
    const out = text.split('');
    for (const m of text.matchAll(BARE)) {
        let parens = 0;
        let braces = 0;
        for (let i = m.index + m[0].length; i < text.length && text[i] !== '\n' && text[i] !== '\r'; i++) {
            const c = text[i];
            if (c === '\\') {
                out[i] = ' ';
                if (text[i + 1] !== undefined && !'\r\n'.includes(text[i + 1])) out[++i] = ' ';
                continue;
            }
            if (braces) {
                if (c === '{') braces++;
                else if (c === '}' && --braces === 0) out[i] = ',';
                continue;
            }
            if (c === '{' && text[i + 1] !== '{') {
                braces = 1;
                out[i] = ' ';
                continue;
            }
            if (c === '{') out[i++] = ' ';
            else if (c === '(') parens++;
            else if (c === ')' && parens-- === 0) break;
            out[i] = ' ';
        }
    }
    return out.join('');
}

function index(source) {
    const text = blankBare(source);
    const toks = [];
    const symbols = [];
    const methods = [];  // scopes of struct method bodies, each with the struct that owns it
    const file = { start: 0, end: text.length, depth: 0, parent: null };
    const add = (name, o, scope, more) => symbols.push({ name, o, scope, def: true, ...more });

    let nl = true;
    for (const m of text.matchAll(TOKEN)) {
        const t = m[0];
        if (t === '\n' || t.startsWith('/*') || t.startsWith('//')) {
            if (t.includes('\n')) nl = true;
        } else if (/^[ \t]*(#|using[ \t]*[<"])/.test(t)) {
            const def = /^([ \t]*#[ \t]*define[ \t]+)([A-Za-z_]\w*)/.exec(t);
            if (def) add(def[2], m.index + def[1].length, file, {});
        } else {
            toks.push({ t, o: m.index, nl });
            nl = false;
        }
    }

    // match[i] = index of the bracket closing/opening toks[i] (toks.length when unclosed)
    const match = new Array(toks.length).fill(toks.length);
    const open = [];
    toks.forEach(({ t }, i) => {
        if (t === '(' || t === '[' || t === '{') open.push(i);
        else if (t === ')' || t === ']' || t === '}') {
            const want = t === ')' ? '(' : t === ']' ? '[' : '{';
            let k = open.length - 1;
            while (k >= 0 && toks[open[k]].t !== want) k--;
            if (k < 0) return;
            match[open[k]] = i;
            match[i] = open[k];
            open.length = k;
        }
    });

    const at = (i) => (i < toks.length ? toks[i].t : undefined);
    const offset = (i) => (i < toks.length ? toks[i].o : text.length);
    const child = (parent, from, to) => ({ start: from, end: to, depth: parent.depth + 1, parent });
    const visible = (name, scope) => {
        for (let s = scope; s; s = s.parent)
            if (symbols.some((x) => x.name === name && !x.owner && x.scope === s)
                || (s.owner && symbols.some((x) => x.name === name && x.owner === s.owner))) return true;
        return false;
    };

    // Without ';' a new line ends a statement, unless an operator carries it over.
    const ends = (i) => toks[i].nl
        && !/^([=+\-*\/%&|^<>,!?:.]|->|&&|\|\||[-+*\/%&|^!<>=]=|<<=|>>=)$/.test(at(i - 1))
        && !/^(\.|->|&&|\|\||\?|,|=)$/.test(at(i));

    // Index after the statement starting at i.
    function skip(i, end, comma) {
        for (const first = i; i < end; i++) {
            const t = at(i);
            if (t === ';' || t === '}' || t === ')' || (comma && t === ',')) return i;
            if (i > first && ends(i)) return i;
            if (t === '(' || t === '[' || t === '{') i = match[i];
        }
        return i;
    }

    // "<...>", "?", "[...]", "*", "const" after a type name, and the "&" of `T &r = x`
    function typeSuffix(i) {
        for (;;) {
            const t = at(i);
            if (t === '*' || t === '?' || t === 'const' || t === 'volatile') i++;
            else if (t === '[') i = match[i] + 1;
            else if (t === '&' && isName(at(i + 1)) && at(i + 2) === '=') i++;
            else if (t === '<') {
                let depth = 0;
                let k = i;
                for (; k < toks.length && !/^[;{}]$/.test(at(k)); k++) {
                    if (at(k) === '<') depth++;
                    else if (at(k) === '>' && --depth === 0) break;
                }
                if (at(k) !== '>') return i;
                i = k + 1;
            } else return i;
        }
    }

    // Parameters of a function definition: the name is the last word of each comma part.
    function params(from, to, scope) {
        let part = [];
        const flush = () => {
            const pointer = part.findIndex((i) => at(i) === '(' && at(i + 1) === '*' && isName(at(i + 2)));
            const words = part.filter((i) => isName(at(i)) && !QUALIFIERS.has(at(i)) && !AGGREGATE.has(at(i)));
            const name = pointer >= 0 ? part[pointer] + 2 : words[words.length - 1];
            if (name !== undefined && (pointer >= 0 || words.length > 1))
                add(at(name), offset(name), scope, { type: at(words[0]) });
            part = [];
        };
        for (let i = from; i < to; i++) {
            if (at(i) === ',') flush();
            else {
                part.push(i);
                if (at(i) === '<') {
                    const k = typeSuffix(i);
                    if (k > i) i = k - 1;
                } else if (at(i) === '(' || at(i) === '[') {
                    if (at(i) === '(' && at(i + 1) === '*') part.push(i + 1, i + 2);
                    i = match[i];
                }
            }
        }
        flush();
    }

    // Names after a type: variables, fields (owner set), functions and function pointers.
    function declarators(i, end, scope, type, quals, owner) {
        const where = owner ? { owner, type } : { type };
        for (;;) {
            while (at(i) === '*' || at(i) === 'const') i++;
            let name = i;
            let pointer = false;
            if (at(i) === '(' && at(i + 1) === '*' && isName(at(i + 2))) {
                name = i + 2;
                pointer = true;
                i = match[i] + 1;
                if (at(i) === '(') i = match[i] + 1;
            } else if (isName(at(i))) i++;
            else return i;

            if (!pointer && !owner && scope === file && at(i) === '(') {
                const close = match[i];
                if (at(close + 1) === '{') {
                    const body = close + 1;
                    const inner = child(scope, offset(i), offset(match[body]));
                    add(at(name), offset(name), scope, { type, isStatic: quals.has('static') });
                    params(i + 1, close, inner);
                    block(body + 1, Math.min(match[body], toks.length), inner);
                    return match[body] + 1;
                }
                add(at(name), offset(name), scope, { type, def: false, isStatic: quals.has('static') });
                return close + 1;
            }
            if (!pointer && owner && at(i) === '(' && at(match[i] + 1) === '{') {  // a struct method
                const close = match[i];
                const brace = close + 1;
                const inner = child(scope, offset(i), offset(match[brace]));
                inner.owner = owner;
                methods.push(inner);
                add(at(name), offset(name), scope, where);
                params(i + 1, close, inner);
                block(brace + 1, Math.min(match[brace], toks.length), inner);
                return match[brace] + 1;
            }
            add(at(name), offset(name), scope, { ...where, def: !quals.has('extern'), isStatic: quals.has('static') });
            if (i < end && !ends(i)) i = skip(i, end, true);
            if (at(i) !== ',') return i;
            i++;
        }
    }

    // struct/union/enum with a body; returns the index of the closing brace
    function body(brace, kind, owner, scope) {
        const close = match[brace];
        const last = Math.min(close, toks.length);
        for (let i = brace + 1; i < last;) {
            let next = i + 1;
            if (kind === 'enum') {
                if (isName(at(i))) {
                    add(at(i), offset(i), scope, {});
                    next = at(i + 1) === '(' ? match[i + 1] + 1 : i + 1;
                    next = skip(next, last, true);
                    if (at(next) === ',') next++;
                }
            } else next = member(i, last, owner, scope);
            i = Math.max(next, i + 1);
        }
        return close;
    }

    function member(i, end, owner, scope) {
        while (QUALIFIERS.has(at(i))) i = at(i + 1) === '(' ? match[i + 1] + 1 : i + 1;
        if (AGGREGATE.has(at(i))) {
            const kind = at(i);
            const tag = isName(at(i + 1)) ? at(i + 1) : undefined;
            const brace = tag ? i + 2 : i + 1;
            if (at(brace) === '{') {
                const inner = tag ? { name: tag } : { name: undefined };
                if (tag) add(tag, offset(i + 1), scope, { isType: true });
                const close = body(brace, kind, inner, scope);
                if (!isName(at(close + 1)) && at(close + 1) !== '*') {
                    if (!tag) symbols.forEach((s) => { if (s.owner === inner) s.owner = owner; });
                    return close + 1;
                }
                inner.name = inner.name || `anonymous@${brace}`;
                return declarators(close + 1, end, scope, inner.name, new Set(), owner);
            }
            return tag ? declarators(i + 2, end, scope, tag, new Set(), owner) : i + 1;
        }
        if (!isName(at(i))) return i + 1;
        const type = at(i);
        let k = i + 1;
        while (BUILTIN.has(type) && BUILTIN.has(at(k))) k++;
        return declarators(typeSuffix(k), end, scope, type, new Set(), owner);
    }

    function typedef(i, end, scope) {
        if (AGGREGATE.has(at(i))) {
            const kind = at(i);
            const tag = isName(at(i + 1)) ? at(i + 1) : undefined;
            const brace = tag ? i + 2 : i + 1;
            if (at(brace) === '{') {
                const owner = { name: tag };
                if (tag) add(tag, offset(i + 1), scope, { isType: true });
                let k = body(brace, kind, owner, scope) + 1;
                while (at(k) === '*') k++;
                if (!isName(at(k))) return k;
                owner.name = tag || at(k);
                if (at(k) !== tag) add(at(k), offset(k), scope, { isType: true, alias: tag });
                return k + 1;
            }
        }
        const last = skip(i, end);
        let name;
        for (let k = i; k < last; k++) {
            if (at(k) === '(' && at(k + 1) === '*' && isName(at(k + 2))) {
                name = k + 2;
                break;
            }
            if (at(k) === '(' || at(k) === '[') k = match[k];
            else if (isName(at(k))) name = k;
        }
        if (name !== undefined) {
            const alias = AGGREGATE.has(at(i)) ? at(i + 1) : undefined;
            if (alias !== at(name)) add(at(name), offset(name), scope, { isType: true, alias });
        }
        return last;
    }

    // What a statement starting with "name =" gives the new variable.
    function inferred(i) {
        if (at(i) === '(' && isName(at(i + 1))) return at(i + 1);
        if (!isName(at(i))) return undefined;
        return at(i + 1) === '{' ? at(i) : `=${at(i)}`;
    }

    // `if (init; cond)` and `if (T x = v)`: the parentheses at `open` declare a name.
    function declaresInParens(open) {
        for (let k = open + 1; k < match[open] && k < toks.length; k++) {
            if (at(k) === ';') return true;
            if (at(k) === '(' || at(k) === '[' || at(k) === '{') k = match[k];
        }
        const name = typeSuffix(open + 2);
        return isName(at(open + 1)) && isName(at(name)) && at(name + 1) === '=';
    }

    function statement(i, end, scope) {
        let t = at(i);
        if (t === ';' || t === '}' || t === ')' || t === ':') return i + 1;
        if (t === '{') {
            block(i + 1, Math.min(match[i], end), child(scope, offset(i), offset(match[i])));
            return match[i] + 1;
        }
        if ((t === 'extern' || t === 'export') && at(i + 1) && at(i + 1)[0] === '"') {
            if (at(i + 2) !== '{') return i + 2;
            block(i + 3, Math.min(match[i + 2], end), scope);
            return match[i + 2] + 1;
        }
        if (t === 'for' && at(i + 1) === '(') {
            const close = Math.min(match[i + 1], end);
            const inner = child(scope, offset(i), text.length);
            let colon = i + 2;
            while (colon < close && at(colon) !== ':' && at(colon) !== ';') colon++;
            if (at(colon) === ':' && isName(at(colon - 1))) add(at(colon - 1), offset(colon - 1), inner, {});
            else if (i + 2 < close) statement(i + 2, close, inner);
            if (close + 1 >= end) return close + 1;
            const next = statement(close + 1, end, inner);
            inner.end = offset(next - 1);
            return next;
        }
        if ((t === 'if' || t === 'switch') && at(i + 1) === '(' && declaresInParens(i + 1)) {
            const close = Math.min(match[i + 1], end);
            const inner = child(scope, offset(i), text.length);
            statement(i + 2, close, inner);
            if (close + 1 >= end) return close + 1;
            let next = statement(close + 1, end, inner);
            while (at(next) === 'else' && next < end) next = statement(next + 1, end, inner);
            inner.end = offset(next - 1);
            return next;
        }
        if ((t === 'if' || t === 'while' || t === 'switch') && at(i + 1) === '(') return match[i + 1] + 1;
        if ((t === 'defer' || t === '_Defer') && (isName(at(i + 1)) || at(i + 1) === '{' || at(i + 1) === '*'))
            return i + 1;
        if (t === 'else' || t === 'do' || t === 'scope' || t === 'default') return i + 1;
        if (t === 'case') {
            while (i < end && at(i) !== ':') i++;
            return i + 1;
        }
        if (STATEMENT.has(t)) return i + 1 < end && !ends(i + 1) ? skip(i + 1, end) : i + 1;

        const quals = new Set();
        while (QUALIFIERS.has(at(i))) {
            quals.add(at(i));
            i = at(i) === 'align' && at(i + 1) === '(' ? match[i + 1] + 1 : i + 1;
        }
        t = at(i);
        if (quals.size && t === '&' && isName(at(i + 1)) && at(i + 2) === '=') {  // auto &r = x
            add(at(i + 1), offset(i + 1), scope, { type: inferred(i + 3), guessed: false });
            return skip(i + 2, end);
        }
        if (t === 'typedef') return typedef(i + 1, end, scope);
        if (AGGREGATE.has(t)) {
            const tag = isName(at(i + 1)) ? at(i + 1) : undefined;
            let brace = tag ? i + 2 : i + 1;
            if (at(brace) === '(') brace = match[brace] + 1;
            if (at(brace) === '{') {
                const owner = { name: tag || `anonymous@${brace}` };
                if (tag) add(tag, offset(i + 1), scope, { isType: true });
                const close = body(brace, t, owner, scope);
                const k = close + 1;
                const follows = k < end && !toks[k].nl && (isName(at(k)) || at(k) === '*');
                return follows ? declarators(k, end, scope, owner.name, quals) : k;
            }
            if (!tag) return i + 1;
            const k = i + 2;
            if (k >= end || at(k) === ';' || at(k) === '}' || toks[k].nl) {
                add(tag, offset(i + 1), scope, { isType: true, def: false });
                return k;
            }
            return declarators(typeSuffix(k), end, scope, tag, quals);
        }
        if (t === '(') {
            // (a, b) = ...
            const close = match[i];
            if (at(close + 1) === '=')
                for (let k = i + 1; k < close; k++)
                    if (isName(at(k)) && !visible(at(k), scope)) add(at(k), offset(k), scope, {});
            return skip(i, end);
        }
        if (!isName(t)) return skip(i, end);

        if (at(i + 1) === '=') {
            if (quals.size || !visible(t, scope))
                add(t, offset(i), scope, { type: inferred(i + 2), isStatic: quals.has('static'), guessed: !quals.size });
            return skip(i + 1, end);
        }
        let k = i + 1;
        while (BUILTIN.has(t) && BUILTIN.has(at(k))) k++;
        k = typeSuffix(k);
        const named = k < end && !toks[k].nl && (isName(at(k)) || (at(k) === '(' && at(k + 1) === '*' && BUILTIN.has(t)));
        return named ? declarators(k, end, scope, t, quals) : skip(i, end);
    }

    function block(i, end, scope) {
        while (i < end) i = Math.max(statement(i, end, scope), i + 1);
    }

    block(0, toks.length, file);
    return { toks, match, symbols, methods };
}

function seen(symbols, name, o) {
    const found = symbols.filter((s) => !s.owner && s.name === name && s.scope.start <= o && o <= s.scope.end
        && (s.scope.depth === 0 || s.o <= o));
    const depth = Math.max(...found.map((s) => s.scope.depth));
    return found.filter((s) => s.scope.depth === depth);
}

// Struct name of the expression ending at toks[k], to pick the right field.
function typeOf(idx, k, hops = 0) {
    const { toks, match, symbols } = idx;
    while (toks[k] && (toks[k].t === ']' || toks[k].t === ')')) k = match[k] - 1;
    if (!toks[k] || hops > 8) return undefined;
    const { t, o } = toks[k];
    const member = toks[k - 1] && (toks[k - 1].t === '.' || toks[k - 1].t === '->');
    let type;
    if (member) {
        const owner = typeOf(idx, k - 2, hops + 1);
        const field = symbols.find((s) => s.owner && s.name === t && s.owner.name === owner);
        type = field && field.type;
    } else {
        const found = seen(symbols, t, o);
        type = found.length ? found[found.length - 1].type : undefined;
    }
    for (let i = 0; type && i < 8; i++) {
        const from = type[0] === '=' ? type.slice(1) : undefined;
        const next = symbols.find((s) => !s.owner && s.name === (from || type) && (from || s.alias));
        if (!next) return from ? undefined : type;
        type = from ? next.type : next.alias;
    }
    return type;
}

// The `"x.hn"` names on the `using` lines: { name, start, end }.
function usings(source) {
    const out = [];
    for (const m of source.matchAll(TOKEN)) {
        if (!/^[ \t]*using[ \t]*[<"]/.test(m[0])) continue;
        for (const part of m[0].matchAll(/<[^>\n]*>|"([^"\n]*)"|\/[\/*].*/g)) {
            if (part[0][0] === '/') break;
            const start = m.index + part.index;
            if (part[1]) out.push({ name: part[1], start, end: start + part[0].length });
        }
    }
    return out;
}

// The file a `using` in `file` means, as the compiler finds it; undefined if it is not a .hn name.
function usedPath(file, name) {
    const ext = path.extname(name);
    if (ext && ext !== '.hn') return undefined;
    return path.resolve(path.dirname(file), ext ? name : `${name}.hn`);
}

// What the files reached from `file` through `using` offer it: their file-level names and struct members.
// `read(path)` gives a file's text, or undefined.
function fromUsed(file, source, read) {
    const outside = { start: 0, end: Infinity, depth: 0, parent: null };
    const seenFiles = new Set([path.resolve(file)]);
    const queue = [[file, source]];
    const symbols = [];
    for (const [from, text] of queue) {
        for (const u of usings(text)) {
            const used = usedPath(from, u.name);
            if (!used || seenFiles.has(used)) continue;
            seenFiles.add(used);
            const body = read(used);
            if (body === undefined) continue;
            queue.push([used, body]);
            const all = index(body).symbols;
            const hidden = new Set(all.filter((s) => s.isStatic && !s.owner && s.scope.depth === 0).map((s) => s.name));
            for (const s of all)
                if (s.owner) symbols.push({ ...s, scope: outside, file: used });
                else if (s.scope.depth === 0 && !hidden.has(s.name)) symbols.push({ ...s, scope: outside, file: used });
        }
    }
    return symbols;
}

// Where the name at `offset` comes from: offsets in this file, or { file, o } for one of `others` (from
// fromUsed). wantDeclaration: prototypes first. null: not a name in code (comment, string). []: not found.
function lookup(idx, offset, wantDeclaration, others = []) {
    const { toks } = idx;
    // a `static` of this file hides the same name elsewhere
    const mine = new Set(idx.symbols.filter((s) => s.isStatic && !s.owner && s.scope.depth === 0).map((s) => s.name));
    const symbols = others.length ? idx.symbols.concat(others.filter((s) => s.owner || !mine.has(s.name))) : idx.symbols;
    const all = { ...idx, symbols };
    const k = toks.findIndex((x) => x.o <= offset && offset < x.o + x.t.length);
    if (k < 0) {
        const macro = symbols.find((s) => s.o <= offset && offset < s.o + s.name.length);
        return macro ? [macro.o] : null;
    }
    const { t, o } = toks[k];
    if (!isName(t)) return null;
    const prev = k > 0 ? toks[k - 1].t : undefined;

    let found;
    const here = idx.symbols.find((s) => s.o === o);
    if (here && !here.guessed) {
        found = here.owner ? [here]
            : symbols.filter((s) => !s.owner && s.name === t && (s.scope === here.scope || (s.file && here.scope.depth === 0)));
    } else if (prev === '.' || prev === '->') {
        const fields = symbols.filter((s) => s.owner && s.name === t);
        const owner = typeOf(all, k - 2);
        const exact = fields.filter((s) => s.owner.name === owner);
        found = exact.length ? exact : fields;
    } else {
        found = seen(symbols, t, o);
        const global = symbols.filter((s) => s.file && !s.owner && s.name === t && !s.isType);
        if (global.length && found.every((s) => s.guessed || s.file)) found = global;
        if (AGGREGATE.has(prev)) found = found.filter((s) => s.isType);
        const method = idx.methods.find((m) => m.start <= o && o <= m.end);
        if (method && found.every((s) => s.scope.depth === 0)) {  // a member of `this` wins over a global
            const own = symbols.filter((s) => s.owner === method.owner && s.name === t);
            if (own.length) found = own;
        }
    }
    const preferred = found.filter((s) => s.def !== Boolean(wantDeclaration));
    return (preferred.length ? preferred : found).map((s) => (s.file ? { file: s.file, o: s.o } : s.o));
}

// Where `name` is declared in `clang -E -dD` output: { file, line (from 0), column }.
function findInC(output, name) {
    const define = new RegExp(`^#define ${name}(?!\\w)`);
    const type = new RegExp(`\\b(struct|union|enum)\\s+${name}\\s*\\{|(\\}|\\btypedef\\b[^;(]*?)[\\s*]${name}\\s*(\\[[^\\]]*\\]\\s*)*;`);
    const call = new RegExp(`\\b${name}\\s*\\(`);
    let file = '';
    let line = 0;
    let depth = 0;
    for (const text of output.split(/\r?\n/)) {
        const marker = /^# (\d+) "((?:\\.|[^"\\])*)"/.exec(text);
        if (marker) {
            line = Number(marker[1]) - 1;
            file = marker[2].replace(/\\(.)/g, '$1');
            continue;
        }
        const directive = text.startsWith('#');
        if (file && !file.startsWith('<')) {
            if (define.test(text) || (!directive && (type.test(text) || (depth === 0 && call.test(text)))))
                return { file, line, column: Math.max(text.search(new RegExp(`\\b${name}\\b`)), 0) };
        }
        if (!directive)
            for (const c of text.replace(/"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'/g, '')) {
                if (c === '{') depth++;
                else if (c === '}') depth--;
            }
        line++;
    }
    return null;
}

module.exports = { index, lookup, findInC, usings, usedPath, fromUsed };
