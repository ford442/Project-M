// Every HTML page a deployed module opens has to be one deploy.py ships.
//
// The floating remote went out with `openRemote()` opening
// `./projectm-remote.html` while DEPLOY_HTML_GLOBS listed only the pages that
// existed when it was written: the button worked in every local checkout and
// opened a 404 on the site. The check reads the deploy globs out of deploy.py
// and every page-opening reference out of the deployed modules, so the next
// page cannot be missed the same way.

import assert from 'node:assert/strict';
import { existsSync, readdirSync, readFileSync } from 'node:fs';
import { dirname, join, relative } from 'node:path';
import test from 'node:test';
import { fileURLToPath } from 'node:url';

const repoRoot = join(dirname(fileURLToPath(import.meta.url)), '..', '..');
const htmlRoot = join(repoRoot, 'html');

/** The string literals of `DEPLOY_HTML_GLOBS` in deploy.py. */
export function readDeployGlobs(source = readFileSync(join(repoRoot, 'deploy.py'), 'utf8')) {
    const block = /^DEPLOY_HTML_GLOBS\b[^=]*=\s*\[([\s\S]*?)^\]/m.exec(source);
    assert.ok(block, 'deploy.py declares DEPLOY_HTML_GLOBS');
    // Comments may contain quotes ("Use **/* — ..."), so drop them before matching literals.
    const code = block[1].replace(/#.*$/gm, '');
    return [...code.matchAll(/"([^"]+)"/g)].map((match) => match[1]);
}

/** A repo-relative glob (`*` within a segment, `**` across them) as a RegExp. */
export function globToRegExp(glob) {
    let source = '';
    for (let i = 0; i < glob.length; i += 1) {
        const char = glob[i];
        if (char === '*' && glob[i + 1] === '*') {
            source += '.*';
            i += 1;
            if (glob[i + 1] === '/') i += 1;
        } else if (char === '*') {
            source += '[^/]*';
        } else if (char === '?') {
            source += '[^/]';
        } else {
            source += char.replace(/[.+^${}()|[\]\\]/g, '\\$&');
        }
    }
    return new RegExp(`^${source}$`);
}

/** The first-party modules under html/ that deploy (the .js and .ts the globs ship, no vendored builds). */
function deployedModules() {
    const found = [];
    const walk = (dir) => {
        for (const entry of readdirSync(dir, { withFileTypes: true })) {
            const full = join(dir, entry.name);
            if (entry.isDirectory()) {
                if (
                    !['node_modules', 'vendor', 'flac-decode', 'xm-player', 'flac-player', 'generated'].includes(
                        entry.name
                    )
                )
                    walk(full);
            } else if (/\.js$/.test(entry.name)) {
                found.push(full);
            }
        }
    };
    walk(htmlRoot);
    return found;
}

/**
 * The `.html` pages a module's source names where it opens one:
 * `new URL('./x.html', ...)` (the shell resolves against the page's own URL, so
 * the name is relative to the html root), `open('x.html', ...)`, and a
 * `'./x.html'` constant (the remote's protocol module keeps its page name in
 * one, and `new URL(REMOTE_PAGE, ...)` opens it).
 */
export function pagesOpenedBy(source) {
    const pages = new Set();
    const patterns = [
        /new URL\(\s*['"`]([^'"`$]+\.html)(?:[?#][^'"`]*)?['"`]/g,
        /\.open\(\s*['"`]([^'"`$]+\.html)(?:[?#][^'"`]*)?['"`]/g,
        /['"`](\.\/[\w.-]+\.html)['"`]/g,
    ];
    for (const pattern of patterns) {
        for (const match of source.matchAll(pattern)) {
            if (/^[a-z]+:\/\//i.test(match[1])) continue;
            pages.add(match[1].replace(/^\.\//, ''));
        }
    }
    return [...pages];
}

test("the globs reader sees deploy.py's page entries", () => {
    const globs = readDeployGlobs();
    assert.ok(globs.includes('html/projectm-core.html'));
    assert.ok(globs.includes('html/flac-player/**/*'), 'comments with quotes do not hide entries');
});

test('the glob matcher treats * as one segment and ** as any depth', () => {
    assert.ok(globToRegExp('html/projectm-*.js').test('html/projectm-remote.js'));
    assert.ok(!globToRegExp('html/projectm-*.js').test('html/sub/projectm-remote.js'));
    assert.ok(globToRegExp('html/flac-player/**/*').test('html/flac-player/a/b.html'));
    assert.ok(globToRegExp('html/projectm*.1ink').test('html/projectm_panel2.1ink'));
});

test('every page a deployed module opens matches a deploy glob', () => {
    const matchers = readDeployGlobs().map(globToRegExp);
    const modules = deployedModules();
    assert.ok(modules.length > 20, `found the deployed modules (${modules.length})`);
    const references = [];
    for (const file of modules) {
        for (const page of pagesOpenedBy(readFileSync(file, 'utf8'))) references.push({ file, page });
    }
    assert.ok(
        references.some((ref) => ref.page === 'projectm-remote.html'),
        "the shell's openRemote() reference is found (the scan itself works)"
    );
    for (const { file, page } of references) {
        const repoPath = `html/${page}`;
        assert.ok(
            existsSync(join(repoRoot, repoPath)),
            `${relative(repoRoot, file)} opens ${page}, which is not in html/`
        );
        assert.ok(
            matchers.some((matcher) => matcher.test(repoPath)),
            `${relative(repoRoot, file)} opens ${page}, but no DEPLOY_HTML_GLOBS entry in deploy.py ships ${repoPath}`
        );
    }
});

test('the check fails for a page the globs miss', () => {
    const globs = readDeployGlobs(
        readFileSync(join(repoRoot, 'deploy.py'), 'utf8').replace('"html/projectm-remote.html"', '"html/nothing.html"')
    );
    assert.ok(!globs.map(globToRegExp).some((matcher) => matcher.test('html/projectm-remote.html')));
});

test('the mash-up corpus the page fetches is deployed', () => {
    const module = readFileSync(join(htmlRoot, 'app-shell', 'mashup.js'), 'utf8');
    assert.match(module, /new URL\('\.\.\/mashup_corpus\.json', import\.meta\.url\)/);
    assert.ok(existsSync(join(htmlRoot, 'mashup_corpus.json')));
    assert.ok(readDeployGlobs().some((glob) => globToRegExp(glob).test('html/mashup_corpus.json')));
});
