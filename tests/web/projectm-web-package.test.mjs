// Smoke tests for the built @projectm/web package.
//
// The package is assembled by packages/web/scripts/build.mjs (vendor -> declare
// -> bundle) and, unlike the html/ sources, nothing else exercises the result.
// These assert the properties that silently break a published tarball: a broken
// exports map, a file that is only reachable at run time going missing, and
// `import.meta.url` landing in a file at the wrong directory depth.
//
// scripts/test_web_embed.sh runs the package build before this suite.

import assert from 'node:assert/strict';
import test from 'node:test';
import { readFileSync, existsSync, readdirSync } from 'node:fs';
import { join, dirname, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import vm from 'node:vm';

const repoRoot = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..');
const packageRoot = join(repoRoot, 'packages', 'web');
const distRoot = join(packageRoot, 'dist');
const pkg = JSON.parse(readFileSync(join(packageRoot, 'package.json'), 'utf8'));

/** Every path the exports map and `files` promise, flattened. */
function exportTargets() {
    const targets = [];
    for (const [subpath, value] of Object.entries(pkg.exports)) {
        if (typeof value === 'string') {
            targets.push([subpath, value]);
            continue;
        }
        for (const [condition, target] of Object.entries(value)) {
            targets.push([`${subpath} (${condition})`, target]);
        }
    }
    return targets;
}

test('every exports target exists in the built package', () => {
    for (const [label, target] of exportTargets()) {
        assert.ok(
            existsSync(join(packageRoot, target)),
            `exports ${label} -> ${target} does not exist; run packages/web build`,
        );
    }
});

test('the bin entry exists and is listed in files', () => {
    for (const target of Object.values(pkg.bin)) {
        assert.ok(existsSync(join(packageRoot, target)), `bin ${target} missing`);
    }
    assert.ok(
        pkg.files.some((entry) => entry === 'scripts/fetch-wasm.mjs'),
        'the bin script must be in `files` or `npm pack` drops it',
    );
});

test('the render worker ships and is still a standalone classic worker', () => {
    // projectm-render-worker-host.js loads it as
    // `new Worker(new URL('./projectm-render-worker.js', import.meta.url))`,
    // which the build's import-graph scan cannot see. It was missing from the
    // package entirely before, so the worker topology 404'd for npm consumers.
    const worker = join(distRoot, 'projectm-render-worker.js');
    assert.ok(existsSync(worker), 'dist/projectm-render-worker.js is missing');

    const source = readFileSync(worker, 'utf8');
    assert.ok(source.includes('self.onmessage'), 'worker lost its message handler');
    assert.ok(source.includes('importScripts'), 'worker is no longer a classic worker');
    // A classic script parses as a vm.Script; top-level `import`/`export` does
    // not. This is the check that the build never folds the worker into an ES
    // module, and it beats grepping for keywords that also occur in strings.
    new vm.Script(source, { filename: 'projectm-render-worker.js' });

    // The parts it importScripts() resolve against the worker's own URL, so
    // they must sit next to it in dist/ under the same relative paths.
    const parts = [...source.matchAll(/['"]\.\/(worker\/[\w-]+\.js)['"]/g)].map((match) => match[1]);
    assert.deepEqual(parts.sort(), [
        'worker/capture.js',
        'worker/engine-hooks.js',
        'worker/live-texture.js',
        'worker/message-handlers.js',
        'worker/module-options.js',
        'worker/pcm-ring.js',
        'worker/stats.js',
        'worker/webgpu.js',
    ]);
    for (const part of parts) {
        const path = join(distRoot, part);
        assert.ok(existsSync(path), `dist/${part} is missing`);
        const partSource = readFileSync(path, 'utf8');
        assert.equal(partSource, readFileSync(join(repoRoot, 'html', part), 'utf8'));
        new vm.Script(partSource, { filename: part });
    }
});

test('the AudioWorklet processor ships next to the bundle that loads it', () => {
    // html/projectm-worklet-playback.js resolves the processor against its own
    // module URL, which after bundling is a file in dist/. A bare relative URL
    // resolved against the embedding page instead, so npm consumers got a 404
    // for a file the package never contained.
    const processor = join(distRoot, 'worklets', 'projectm-audio-processor.js');
    assert.ok(existsSync(processor), 'dist/worklets/projectm-audio-processor.js is missing');
    assert.equal(
        readFileSync(processor, 'utf8'),
        readFileSync(join(repoRoot, 'html', 'worklets', 'projectm-audio-processor.js'), 'utf8'),
        'the shipped processor must be the repo\'s, byte for byte (it is not minified or renamed)',
    );

    // The URL is built from import.meta.url in the bundle, not written as a bare path.
    // (The processor names itself in a comment, so it is not one of the bundles.)
    const chunks = readdirSync(distRoot).filter((name) => name.endsWith('.js'));
    const referencing = chunks.filter((name) => readFileSync(join(distRoot, name), 'utf8').includes('projectm-audio-processor.js'));
    assert.ok(referencing.length > 0, 'no bundle references the processor');
    for (const name of referencing) {
        const source = readFileSync(join(distRoot, name), 'utf8');
        assert.match(
            source,
            /new URL\(["']worklets\/projectm-audio-processor\.js["'],[^)]*\)/,
            `${name} must resolve the processor with new URL(..., <module url>), not a page-relative string`,
        );
    }
});

test('import.meta.url only appears in files at the dist root', () => {
    // `import.meta.url` resolves against the containing FILE's directory. The
    // render worker URL and the default WASM base (`./pm/...`) are both relative
    // to it, so a shared chunk emitted into a subdirectory resolves one level
    // too deep and 404s. Keep every emitted module flat.
    const walk = (dir, prefix = '') => readdirSync(dir, { withFileTypes: true })
        .flatMap((entry) => (entry.isDirectory()
            ? walk(join(dir, entry.name), `${prefix}${entry.name}/`)
            : [[`${prefix}${entry.name}`, join(dir, entry.name)]]));

    for (const [rel, absolute] of walk(distRoot)) {
        if (!rel.endsWith('.js')) continue;
        if (!readFileSync(absolute, 'utf8').includes('import.meta.url')) continue;
        assert.ok(
            !rel.includes('/'),
            `${rel} uses import.meta.url but is not at the dist root; `
            + 'relative asset URLs inside it will resolve to the wrong directory',
        );
    }
});

test('the ESM bundle exports the element API and registers the element', async () => {
    // The element subclasses HTMLElement at module scope and self-registers when
    // the custom-element globals exist, so importing it needs both present.
    const defined = [];
    globalThis.HTMLElement = class {};
    globalThis.customElements = {
        get: (tag) => defined.find((entry) => entry.tag === tag)?.ctor,
        define: (tag, ctor) => defined.push({ tag, ctor }),
    };

    const module = await import(`file://${join(distRoot, 'projectm-web.js')}`);
    assert.deepEqual(defined.map((entry) => entry.tag), ['project-m-visualizer']);
    for (const name of [
        'ProjectMVisualizerElement',
        'registerProjectMElement',
        'ELEMENT_TAG',
        'OBSERVED_ATTRIBUTES',
        'buildProjectMWasmUrls',
    ]) {
        assert.ok(name in module, `dist/projectm-web.js does not export ${name}`);
    }
    // The `.` entry deliberately does NOT re-export the context API; it lives at
    // `@projectm/web/context`. The hand-written types used to claim otherwise.
    assert.ok(!('ProjectMContext' in module), 'context API leaked into the element entry');
});

test('the context bundle exports the context API', async () => {
    const module = await import(`file://${join(distRoot, 'context.js')}`);
    assert.ok('ProjectMContext' in module);
    assert.ok('createProjectMContext' in module);
});

test('the IIFE bundle is syntactically valid and self-contained', () => {
    const source = readFileSync(join(distRoot, 'projectm-web.iife.js'), 'utf8');
    // Throws on a syntax error without executing anything.
    new vm.Script(source, { filename: 'projectm-web.iife.js' });
    assert.ok(
        !source.includes('import.meta'),
        'import.meta does not exist in a classic script; the build must substitute it',
    );
    assert.ok(source.includes('__projectmScriptUrl'), 'missing the import.meta.url substitute');
});

test('the video exporter ships beside the bundles, and only the first export loads it', async () => {
    const read = (file) => readFileSync(join(distRoot, file), 'utf8');
    const worker = read('projectm-export-worker.js');
    new vm.Script(worker, { filename: 'projectm-export-worker.js' });
    assert.ok(worker.includes('./worker/module-options.js'));

    // The frame loop and the muxer are one file, with the muxer's licence notice.
    const run = read('projectm-export-run.js');
    assert.doesNotMatch(run, /\bfrom\s*["']\./, 'a file the worker import()s must be self-contained');
    assert.match(run, /Mediabunny/);
    assert.match(run, /Mozilla Public License/);
    assert.equal(typeof (await import(`file://${join(distRoot, 'projectm-export-run.js')}`)).renderExport, 'function');

    const page = await import(`file://${join(distRoot, 'projectm-export.js')}`);
    assert.equal(typeof page.exportFormats, 'function');
    for (const bundle of ['context.js', 'projectm-web.js', 'projectm-web.iife.js']) {
        assert.doesNotMatch(read(bundle), /Mp4OutputFormat|Mozilla Public License/, `${bundle} carries the muxer`);
    }
    assert.match(read('projectm-web.iife.js'), /import\(["']\.\/projectm-export\.js["']\)/);
});

test('generated declarations cover the public entry points', () => {
    for (const entry of [
        'types/staging/projectm-element.d.ts',
        'types/staging/projectm-context.d.ts',
        'types/staging/projectm-export.d.ts',
        'types/staging/projectm-wasm-version.d.ts',
        'types/staging/generated/projectm-wasm-api.d.ts',
        'types/src/react.d.ts',
        'types/src/svelte.d.ts',
        'types/src/vue.d.ts',
    ]) {
        assert.ok(existsSync(join(distRoot, entry)), `missing dist/${entry}`);
    }
});

test('staging is not published', () => {
    assert.ok(
        !pkg.files.includes('staging'),
        'staging/ is a build intermediate and must not ship',
    );
});

test('the package documents itself: a changelog entry per version, a README without a stale version, types for every subpath', () => {
    const changelog = readFileSync(join(packageRoot, 'CHANGELOG.md'), 'utf8');
    assert.match(changelog, new RegExp(`^## ${pkg.version.replace(/\./g, '\\.')}\\b`, 'm'), `CHANGELOG.md has no "## ${pkg.version}" entry`);
    assert.match(changelog, /^## Unreleased/m);
    assert.ok(pkg.files.includes('CHANGELOG.md'), 'CHANGELOG.md must be in `files`');

    const readme = readFileSync(join(packageRoot, 'README.md'), 'utf8');
    assert.doesNotMatch(readme, /Limitations \(v\d/, 'a version-pinned Limitations heading goes stale on the next release');

    // Every subpath a consumer can import has declarations, the worker's included.
    for (const [subpath, value] of Object.entries(pkg.exports)) {
        if (subpath === './package.json') continue;
        assert.ok(value.types, `exports ${subpath} has no "types"`);
    }
});

test('the SDK bundle and html/ build at one language level, read from one constant', () => {
    const build = readFileSync(join(packageRoot, 'scripts', 'build.mjs'), 'utf8');
    assert.match(build, /import \{ EMIT_TARGET \} from '\.\.\/\.\.\/\.\.\/scripts\/build_html_ts\.mjs'/);
    assert.doesNotMatch(build, /target:\s*\['es\d+'\]/, 'a hard-coded target would drift from html/');
    const target = readFileSync(join(repoRoot, 'scripts', 'build_html_ts.mjs'), 'utf8');
    assert.match(target, /export const EMIT_TARGET = 'es2020'/);
});

test('package.json declares no sideEffects field (the element registers itself on import)', () => {
    assert.equal('sideEffects' in pkg, false);
});
