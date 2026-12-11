// Tree-shaking of the built @projectm/web package, seen from a consumer.
//
// packages/web/package.json deliberately has no `sideEffects` field (see the
// note in packages/web/scripts/build.mjs): the element registers itself on
// import, and a `sideEffects: false` would let a bundler drop the bare
// `import '…/projectm-element.js'` the framework wrappers rely on. The
// opposite risk is the SDK dragging the element into a consumer that only wants
// the context API. Both are checked here with real bundlers — esbuild and Vite
// (Rollup) — against a fixture consumer that resolves the package through its
// exports map, exactly as an installed one would.
//
// Needs packages/web/dist (scripts/test_web_embed.sh builds it first).

import assert from 'node:assert/strict';
import { existsSync, mkdirSync, mkdtempSync, rmSync, symlinkSync, writeFileSync } from 'node:fs';
import { createRequire } from 'node:module';
import { tmpdir } from 'node:os';
import { dirname, join, resolve } from 'node:path';
import test, { after, before } from 'node:test';
import { fileURLToPath } from 'node:url';

const packageRoot = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..', 'packages', 'web');
const require = createRequire(join(packageRoot, 'package.json'));
const esbuild = require('esbuild');
const { build: viteBuild } = await import('vite');

/** The consumers: each is one entry file and what it must (not) contain. */
const CONSUMERS = {
    // The element registers itself on import, so a bare import must survive.
    element: { source: `import '@projectm/web';\n`, registersElement: true },
    // A framework wrapper imports the element for its side effect only.
    reactWrapper: {
        source: `import { ProjectMVisualizer } from '@projectm/web/react';\nconsole.log(ProjectMVisualizer);\n`,
        registersElement: true,
    },
    // The context API alone must not pull the custom element in.
    context: {
        source: `import { ProjectMContext } from '@projectm/web/context';\nconsole.log(ProjectMContext);\n`,
        registersElement: false,
    },
    // A one-constant import must stay a one-constant bundle.
    wasmVersion: {
        source: `import { PROJECTM_WASM_BUNDLE } from '@projectm/web/wasm-version';\nconsole.log(PROJECTM_WASM_BUNDLE);\n`,
        registersElement: false,
        maxBytes: 4096,
    },
};

let fixture = '';

before(() => {
    assert.ok(existsSync(join(packageRoot, 'dist', 'context.js')), 'build packages/web first (node scripts/build.mjs)');
    fixture = mkdtempSync(join(tmpdir(), 'projectm-treeshake-'));
    mkdirSync(join(fixture, 'node_modules', '@projectm'), { recursive: true });
    symlinkSync(packageRoot, join(fixture, 'node_modules', '@projectm', 'web'), 'dir');
    writeFileSync(join(fixture, 'package.json'), JSON.stringify({ name: 'fixture-consumer', private: true, type: 'module' }));
    for (const [name, { source }] of Object.entries(CONSUMERS)) writeFileSync(join(fixture, `${name}.js`), source);
});

after(() => {
    if (fixture) rmSync(fixture, { recursive: true, force: true });
});

/** @returns {Promise<string>} The consumer's bundled JavaScript. */
async function bundleWithEsbuild(name) {
    const result = await esbuild.build({
        entryPoints: [join(fixture, `${name}.js`)],
        absWorkingDir: fixture,
        bundle: true,
        write: false,
        format: 'esm',
        minify: true,
        platform: 'browser',
        external: ['react'],
        logLevel: 'error',
    });
    return result.outputFiles.map((file) => file.text).join('\n');
}

/** @returns {Promise<string>} The consumer's bundled JavaScript. */
async function bundleWithVite(name) {
    const output = await viteBuild({
        root: fixture,
        configFile: false,
        logLevel: 'silent',
        build: {
            write: false,
            minify: true,
            lib: { entry: join(fixture, `${name}.js`), formats: ['es'], fileName: 'out' },
            rollupOptions: { external: ['react'] },
        },
    });
    const results = Array.isArray(output) ? output : [output];
    return results
        .flatMap((result) => ('output' in result ? result.output : []))
        .map((chunk) => ('code' in chunk ? chunk.code : ''))
        .join('\n');
}

for (const [bundlerName, bundle] of [
    ['esbuild', bundleWithEsbuild],
    ['Vite (Rollup)', bundleWithVite],
]) {
    for (const [name, expectation] of Object.entries(CONSUMERS)) {
        test(`${bundlerName}: the ${name} consumer ${expectation.registersElement ? 'keeps' : 'does not pull in'} the element registration`, async () => {
            const code = await bundle(name);
            assert.equal(
                /customElements\s*\.\s*define/.test(code),
                expectation.registersElement,
                expectation.registersElement
                    ? 'the bare import was tree-shaken away: <project-m-visualizer> would never register'
                    : 'the consumer wanted no element but got the custom element definition'
            );
            if (expectation.maxBytes) {
                assert.ok(code.length <= expectation.maxBytes, `${name} bundle is ${code.length} bytes (limit ${expectation.maxBytes})`);
            }
        });
    }
}
