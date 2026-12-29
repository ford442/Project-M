// The URL-parameter registry (html/projectm-params.ts): how each kind resolves,
// that the two render topologies are handed the same values, that nothing else
// in html/ reads the URL, and that docs/HOST_LAYER.md's table is current.

import assert from 'node:assert/strict';
import { readdirSync, readFileSync } from 'node:fs';
import { dirname, join, relative, resolve } from 'node:path';
import test from 'node:test';
import { fileURLToPath } from 'node:url';

import { buildContextOptions } from '../../html/app-shell/engine.js';
import { SHELL_PROFILES, resolveRenderConfig } from '../../html/app-shell/config.js';
import { CONTEXT_PROFILES } from '../../html/projectm-context-config.js';
import { setupFpsGovernor } from '../../html/projectm-fps-governor.js';
import { setupMeshQuality } from '../../html/projectm-mesh-quality.js';
import {
    CONTEXT_PROFILE_NAMES,
    MESH_AUTO_LOW_THRESHOLD_CORES,
    PARAM_DEFS,
    isResolvedParams,
    paramsFrom,
    resolveLocationParams,
    resolveMeshQuality,
    resolveParams,
    setLocationQueryParam,
    withQueryParam,
} from '../../html/projectm-params.js';
import { renderParamsTable, withParamsTable } from '../../scripts/generate_params_docs.mjs';

const ROOT = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..');
const HTML = join(ROOT, 'html');

/** A Storage over an object. */
const storageOf = (items = {}) => ({ getItem: (key) => (key in items ? items[key] : null) });

// ---- resolution ----------------------------------------------------------------

test('every entry is documented, has a topology and a default of its kind', () => {
    for (const [key, def] of Object.entries(PARAM_DEFS)) {
        assert.ok(def.doc.length > 10, `${key} has a doc line`);
        assert.ok(def.topologies.length > 0 && def.topologies.every((t) => t === 'main' || t === 'worker'), key);
        switch (def.kind) {
            case 'bool':
                assert.equal(typeof def.default, 'boolean', key);
                break;
            case 'int':
            case 'float':
                assert.equal(typeof def.default, 'number', key);
                break;
            case 'autoFloat':
                assert.ok(def.default === 'auto' || typeof def.default === 'number', key);
                break;
            case 'enum':
                assert.ok(def.default === null || def.values.includes(def.default), `${key} default is a member`);
                break;
            case 'string':
                assert.ok(def.default === null || typeof def.default === 'string', key);
                break;
            default:
                assert.fail(`${key} has an unknown kind`);
        }
    }
    assert.ok(Object.keys(PARAM_DEFS).length >= 50, 'the registry holds the host layer\u2019s whole surface');
});

test('the profile names are the context profiles', () => {
    assert.deepEqual([...CONTEXT_PROFILE_NAMES].sort(), Object.keys(CONTEXT_PROFILES).sort());
});

test('defaults, and a frozen result', () => {
    const p = resolveParams('', null);
    assert.equal(p.targetFps, 60);
    assert.equal(p.governor, true);
    assert.equal(p.meshQuality, 'low', 'one core: auto is low');
    assert.equal(p.profile, null);
    assert.equal(p.rhythmLatency, 'auto');
    assert.equal(p.gpu, 'webgl');
    assert.equal(p.xr, false, 'reserved keys resolve too');
    assert.deepEqual(p.explicit, []);
    assert.ok(Object.isFrozen(p) && Object.isFrozen(p.explicit));
    assert.ok(isResolvedParams(p));
    assert.ok(!isResolvedParams(new URLSearchParams()));
});

test('the URL beats storage beats the default; unusable values fall through', () => {
    const storage = storageOf({ targetFps: '45', qualityGovernor: '0', canvasAA: '1' });
    assert.equal(resolveParams('targetFps=30', storage).targetFps, 30);
    assert.equal(resolveParams('', storage).targetFps, 45);
    assert.equal(resolveParams('targetFps=abc', storage).targetFps, 45, 'unparsable: as if absent');
    assert.equal(resolveParams('targetFps=0', null).targetFps, 60, 'below min: as if absent');
    assert.equal(resolveParams('?governor=1', storage).governor, true, 'a leading ? is fine');
    assert.equal(resolveParams('governor=', storage).governor, false, 'empty: as if absent, so storage decides');
    assert.equal(resolveParams('governor=', null).governor, true);
    assert.equal(resolveParams('aa=0', storage).aa, false);
    assert.deepEqual(resolveParams('aa=0&depth=1', storage).explicit.slice().sort(), ['aa', 'depth', 'governor', 'targetFps']);
    assert.deepEqual(resolveParams('', storage).explicit.slice().sort(), ['aa', 'governor', 'targetFps']);
});

test('storage that throws is ignored', () => {
    const throwing = {
        getItem: () => {
            throw new Error('SecurityError');
        },
    };
    assert.equal(resolveParams('', throwing).targetFps, 60);
});

test('each kind parses what it should', () => {
    assert.equal(resolveParams('capture=true').capture, true);
    assert.equal(resolveParams('capture=FALSE').capture, false);
    assert.equal(resolveParams('capture=maybe').capture, false);
    assert.equal(resolveParams('debugSender').debugSender, true, 'a bare ?key counts for the flags that say so');
    assert.equal(resolveParams('capture').capture, false);
    assert.equal(resolveParams('fboPrecision=HIGH').fboPrecision, 'high');
    assert.equal(resolveParams('fboPrecision=ultra').fboPrecision, null);
    assert.equal(resolveParams('feedback=16').feedback, '16');
    assert.equal(resolveParams('feedback=32').feedback, null);
    assert.equal(resolveParams('lines=Classic').lines, 'classic');
    assert.equal(resolveParams('lines=thick').lines, null);
    assert.equal(resolveParams('lineScale=2.5').lineScale, 2.5);
    assert.equal(resolveParams('lineScale=100').lineScale, 1);
    assert.equal(resolveParams('switchOn=section').switchOn, 'section');
    assert.equal(resolveParams('switchOn=SECTION').switchOn, 'timer', 'case-sensitive enums stay so');
    assert.equal(resolveParams('rhythmLatency=auto').rhythmLatency, 'auto');
    assert.equal(resolveParams('rhythmLatency=35').rhythmLatency, 35);
    assert.equal(resolveParams('rhythmLatency=0').rhythmLatency, 0);
    assert.equal(resolveParams('rhythmLatency=-3').rhythmLatency, 'auto');
    assert.equal(resolveParams('rhythmNudge=-10').rhythmNudge, -10);
    assert.equal(resolveParams('switchBars=32').switchBars, 32);
    assert.equal(resolveParams('switchPhrase=1').switchPhrase, 0, 'a phrase of one bar is no phrase');
    assert.equal(resolveParams('liveTexName=bad-name').liveTexName, 'webcam', 'the allow-list');
    assert.equal(resolveParams('liveTexName=deck_b').liveTexName, 'deck_b');
    assert.equal(resolveParams('presetDuration=12').presetDuration, 12);
    assert.equal(resolveParams('presetDuration=1').presetDuration, 40);
    assert.equal(resolveParams('wasm=034').wasm, '034');
    assert.equal(resolveParams('gpu=WebGPU').gpu, 'webgpu');
});

test('a URLSearchParams and a string resolve alike; paramsFrom passes a resolved set through', () => {
    const fromString = resolveParams('targetFps=24&perfhud=1', null);
    const fromObject = resolveParams(new URLSearchParams('targetFps=24&perfhud=1'), null);
    assert.deepEqual({ ...fromString }, { ...fromObject });
    assert.equal(paramsFrom(fromString), fromString);
    assert.equal(paramsFrom('perfhud=1', null).perfhud, true);
});

test('resolveLocationParams reads the page\u2019s search, storage and core count, each guarded', () => {
    const host = {
        location: { search: '?targetFps=24' },
        localStorage: storageOf({ qualityGovernor: '0' }),
        navigator: { hardwareConcurrency: 16 },
    };
    const p = resolveLocationParams(host);
    assert.equal(p.targetFps, 24);
    assert.equal(p.governor, false);
    assert.equal(p.meshQuality, 'high');
    const sandboxed = {
        location: { search: '?targetFps=24' },
        get localStorage() {
            throw new Error('SecurityError');
        },
        get navigator() {
            throw new Error('nope');
        },
    };
    assert.equal(resolveLocationParams(sandboxed).targetFps, 24);
    assert.equal(resolveLocationParams(null).targetFps, 60);
    assert.equal(resolveLocationParams({}).governor, true);
});

test('withQueryParam and setLocationQueryParam rewrite one key and keep the rest', () => {
    assert.equal(withQueryParam('?aa=1&wasm=034', 'wasm', '040'), 'aa=1&wasm=040');
    assert.equal(withQueryParam('', 'wasm', '040'), 'wasm=040');
    const host = { location: { search: '?aa=1' } };
    setLocationQueryParam(host, 'wasm', '038');
    assert.equal(host.location.search, 'aa=1&wasm=038');
});

// ---- ?governor= and ?meshQuality= behave the same in both topologies ----------

function fakeModule() {
    /** @type {Array<[string, ...unknown[]]>} */
    const calls = [];
    return {
        calls,
        _set_target_fps: (fps) => calls.push(['set_target_fps', fps]),
        _set_quality_governor: (enabled) => calls.push(['set_quality_governor', enabled]),
        _get_quality_tier: () => 0,
        _get_governor_render_scale: () => 1,
        _get_governor_blur_cap: () => -1,
        _set_mesh: (width, height) => calls.push(['set_mesh', width, height]),
    };
}

/**
 * What the worker topology is told (the context options the shell builds, which
 * ProjectMContext forwards in the render worker's `init` message) and what the
 * main-thread topology applies (the governor and mesh-quality setups the shell
 * runs on its module), for one page.
 */
function bothTopologies(query, items, cores) {
    const params = resolveParams(query, storageOf(items), { hardwareConcurrency: cores });
    const options = buildContextOptions(
        /** @type {any} */ ({
            profile: SHELL_PROFILES.core,
            documentRef: { getElementById: () => null },
            windowRef: {},
            params,
            state: { bezel: true, locked: false, transparent: false },
            getUi: () => ({ showStatus() {} }),
            audioRouter: null,
            baseUrl: 'http://localhost/',
            getWasmVersion: () => undefined,
            overrides: undefined,
        })
    );
    const module = fakeModule();
    const governor = setupFpsGovernor(module, { params });
    const mesh = setupMeshQuality(module, { params });
    governor.dispose();
    const meshCall = module.calls.find(([name]) => name === 'set_mesh');
    return {
        worker: { governor: options.qualityGovernor, targetFps: options.targetFps, meshQuality: options.meshQuality },
        main: {
            governor: governor.governorEnabled,
            targetFps: governor.targetFps,
            meshQuality: mesh.quality,
            moduleGovernor: module.calls.find(([name]) => name === 'set_quality_governor')?.[1],
            meshSize: meshCall ? [meshCall[1], meshCall[2]] : null,
        },
        render: resolveRenderConfig(params),
    };
}

test('?governor= means the same in both topologies, empty value included', () => {
    const cases = [
        ['', {}, true],
        ['governor=', {}, true],
        ['governor=0', {}, false],
        ['governor=false', {}, false],
        ['governor=1', { qualityGovernor: '0' }, true],
        ['governor=', { qualityGovernor: '0' }, false], // empty is absent: the stored choice decides, in both
        ['', { qualityGovernor: '0' }, false],
        ['governor=bogus', { qualityGovernor: '0' }, false],
    ];
    for (const [query, items, expected] of cases) {
        const { worker, main, render } = bothTopologies(query, items, 8);
        const label = `?${query} with ${JSON.stringify(items)}`;
        assert.equal(worker.governor, expected, `worker: ${label}`);
        assert.equal(Boolean(main.governor), expected, `main: ${label}`);
        assert.equal(Boolean(main.moduleGovernor), expected, `the module is told: ${label}`);
        assert.equal(render.qualityGovernor, expected, `render config: ${label}`);
    }
});

test('?meshQuality=auto means the same in both topologies, on few and many cores', () => {
    assert.equal(MESH_AUTO_LOW_THRESHOLD_CORES, 8);
    const cases = [
        ['meshQuality=auto', {}, 2, 'low'],
        ['meshQuality=auto', {}, 6, 'low'],
        ['meshQuality=auto', {}, 8, 'high'],
        ['meshQuality=auto', {}, 16, 'high'],
        ['', {}, 6, 'low'],
        ['meshQuality=bogus', {}, 16, 'high'],
        ['meshQuality=low', {}, 16, 'low'],
        ['meshQuality=high', {}, 2, 'high'],
        ['', { meshQuality: 'high' }, 2, 'high'],
        ['meshQuality=', { meshQuality: 'low' }, 16, 'low'],
        ['', { meshQuality: 'auto' }, 4, 'low'],
    ];
    for (const [query, items, cores, expected] of cases) {
        const { worker, main, render } = bothTopologies(query, items, cores);
        const label = `?${query} ${JSON.stringify(items)} on ${cores} cores`;
        assert.equal(worker.meshQuality, expected, `worker: ${label}`);
        assert.equal(main.meshQuality, expected, `main: ${label}`);
        assert.equal(render.meshQuality, expected, `render config: ${label}`);
        assert.deepEqual(main.meshSize, expected === 'low' ? [64, 48] : [80, 60], `grid: ${label}`);
    }
    assert.equal(resolveMeshQuality('auto', 7), 'low');
    assert.equal(resolveMeshQuality('auto', undefined), 'low');
});

// ---- nothing else reads the URL --------------------------------------------------

/** Pages' classic scripts that rewrite or pre-read the URL and cannot import the registry. */
const CLASSIC_QUERY_READERS = new Set(['html/projectm-redirect-stub.js', 'html/flac-player/preboot.js']);

/**
 * Query keys that belong to another page than the visualizer, so they are not
 * settings in PARAM_DEFS: the floating remote is opened as
 * `projectm-remote.html?target=<visualizer instance id>` (docs/HOST_LAYER.md
 * "Remote control protocol"). Per module, so a second reader of `target`
 * still has to declare it.
 */
const OTHER_PAGE_QUERY_KEYS = new Map([['html/projectm-remote-protocol', ['target']]]);

/** @returns {string[]} html/ sources (posix paths relative to the repo) that the host layer ships. */
function hostSources() {
    const out = [];
    const skip = new Set(['node_modules', 'generated', 'flac-decode', 'xm-player', 'vendor']);
    const walk = (dir) => {
        for (const entry of readdirSync(dir, { withFileTypes: true })) {
            if (entry.isDirectory()) {
                if (!skip.has(entry.name)) walk(join(dir, entry.name));
            } else if (/\.(js|ts)$/.test(entry.name) && !entry.name.endsWith('.d.ts') && !/^bundle\./.test(entry.name)) {
                out.push(relative(ROOT, join(dir, entry.name)).split('\\').join('/'));
            }
        }
    };
    walk(HTML);
    return out.sort();
}

/** Drops comments, so prose that shows the pattern is not a hit. */
const code = (source) => source.replace(/\/\*[\s\S]*?\*\//g, '').replace(/(^|[^:])\/\/.*$/gm, '$1');

test('no html/ module outside the registry reads the URL itself', () => {
    const offenders = [];
    for (const file of hostSources()) {
        if (file === 'html/projectm-params.ts' || file === 'html/projectm-params.js') continue;
        // The emitted .js of a .ts is the same code twice; the .ts is the one a person edits.
        const lines = code(readFileSync(join(ROOT, file), 'utf8')).split('\n');
        lines.forEach((line, index) => {
            const hit = /new\s+URLSearchParams\s*\(|\blocation\??\.search\b|\.location\??\.search\b/.test(line);
            if (!hit) return;
            if (CLASSIC_QUERY_READERS.has(file)) {
                const source = readFileSync(join(ROOT, file), 'utf8').split('\n');
                const above = source.slice(0, source.findIndex((l) => l.includes(line.trim())) + 1).join('\n');
                if (/eslint-disable-next-line no-restricted-syntax/.test(above)) return;
            }
            offenders.push(`${file}:${index + 1}: ${line.trim()}`);
        });
    }
    assert.deepEqual(offenders, [], 'read the URL through html/projectm-params.ts');
});

test('every key a module asks a query for is declared in the registry', () => {
    const declared = new Set(Object.keys(PARAM_DEFS));
    const undeclared = [];
    for (const file of hostSources()) {
        const source = code(readFileSync(join(ROOT, file), 'utf8'));
        for (const match of source.matchAll(/\b(?:params|searchParams|query|search)\??\.(?:get|has)\(\s*['"]([^'"]+)['"]/g)) {
            if (OTHER_PAGE_QUERY_KEYS.get(file.replace(/\.(js|ts)$/, ''))?.includes(match[1])) continue;
            if (!declared.has(match[1])) undeclared.push(`${file}: ${match[1]}`);
        }
    }
    assert.deepEqual(undeclared, []);
});

test('a classic query reader names a declared key', () => {
    const preboot = readFileSync(join(HTML, 'flac-player', 'preboot.js'), 'utf8');
    for (const match of preboot.matchAll(/params\.get\('([^']+)'\)/g)) {
        assert.ok(match[1] in PARAM_DEFS, `${match[1]} is declared`);
    }
});

// ---- the docs table -------------------------------------------------------------------

test('docs/HOST_LAYER.md holds the generated parameter table', () => {
    const doc = readFileSync(join(ROOT, 'docs', 'HOST_LAYER.md'), 'utf8');
    assert.equal(withParamsTable(doc), doc, 'run: npm run build:params-docs');
    const table = renderParamsTable();
    for (const key of Object.keys(PARAM_DEFS)) {
        assert.ok(table.includes(`\`?${key}\``), `${key} is in the table`);
    }
});
