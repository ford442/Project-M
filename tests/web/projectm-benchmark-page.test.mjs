// The benchmark page's controller (html/projectm-benchmark.js) without an engine: what it shows
// for the progress it finds in sessionStorage, and what its buttons store. The runs themselves need
// a browser: tests/wasm-smoke/benchmark_page.mjs.

import assert from 'node:assert/strict';
import { test } from 'node:test';

import { bootBenchmarkPage } from '../../html/projectm-benchmark.js';
import {
    BENCHMARK_STORAGE_KEY,
    buildGroups,
    createCellCollector,
    createProgress,
    recordCell,
    skipBackend,
} from '../../html/projectm-benchmark-suite.js';
import { FakeElement } from './helpers/fake-dom.mjs';

function fakeStorage(initial = {}) {
    const values = new Map(Object.entries(initial));
    return {
        getItem: (key) => values.get(key) ?? null,
        setItem: (key, value) => values.set(key, String(value)),
        removeItem: (key) => values.delete(key),
        values,
    };
}

/** A page: every id the controller asks for exists, as the markup guarantees. */
function fakePage({ session = {}, local = {} } = {}) {
    const byId = new Map();
    const documentRef = {
        hidden: false,
        createElement: (tag) => new FakeElement(tag),
        getElementById(id) {
            if (!byId.has(id)) byId.set(id, new FakeElement('div'));
            return byId.get(id);
        },
        querySelectorAll: () => [],
        addEventListener() {},
        removeEventListener() {},
    };
    const copied = [];
    const windowRef = {
        sessionStorage: fakeStorage(session),
        localStorage: fakeStorage(local),
        navigator: {
            userAgent: '',
            hardwareConcurrency: 4,
            clipboard: { writeText: (text) => (copied.push(text), Promise.resolve()) },
        },
        location: {
            reloads: 0,
            reload() {
                this.reloads += 1;
            },
        },
        screen: { width: 1920, height: 1080 },
        devicePixelRatio: 2,
        innerHeight: 900,
    };
    return { documentRef, windowRef, el: (id) => documentRef.getElementById(id), copied };
}

const environment = {
    device: { class: 'discrete', vendor: 'nvidia', software: false },
    platform: 'windows',
    browser: 'chrome 131',
    cores: 16,
    refreshHz: 144,
    screen: { width: 1920, height: 1080, devicePixelRatio: 2 },
    webgpu: true,
    gpuTimerWebgl: true,
    gpuTimerWebgpu: true,
    bundle: '040',
};

/** A finished WebGL 2 run in which 4K did not hold its frame rate, with the WebGPU half skipped. */
function finished() {
    let progress = createProgress({ groups: buildGroups({ feedbackBits: [8] }), environment });
    for (const group of progress.groups.filter((entry) => entry.backend === 'webgl')) {
        for (const preset of progress.presets) {
            const collector = createCellCollector();
            for (let frame = 0; frame <= 30; frame += 1) {
                collector.add({ totalMs: 2, gpuMs: 4, gpuFresh: true }, frame * (group.resolution === '4k' ? 40 : 7));
            }
            progress = recordCell(progress, group.id, preset.id, collector.finish());
        }
    }
    return skipBackend(progress, 'webgpu', 'no WebGPU build of this version');
}

const text = (node) => [node.textContent, ...node.children.map(text)].join(' ');

test('without progress the page shows the form and starts nothing', async () => {
    const page = fakePage();
    await bootBenchmarkPage(page.documentRef, page.windowRef);
    assert.equal(page.el('setup').hidden, false);
    assert.equal(page.el('running').hidden, true);
    assert.equal(page.el('results').hidden, true);
    assert.equal(page.windowRef.location.reloads, 0);
});

test('something else under the storage key is not resumed', async () => {
    const page = fakePage({ session: { [BENCHMARK_STORAGE_KEY]: '{"version":1,"groups":"all"}' } });
    await bootBenchmarkPage(page.documentRef, page.windowRef);
    assert.equal(page.el('setup').hidden, false);
});

test('a finished run shows its table, the record and what it would store', async () => {
    const page = fakePage({ session: { [BENCHMARK_STORAGE_KEY]: JSON.stringify(finished()) } });
    await bootBenchmarkPage(page.documentRef, page.windowRef);
    assert.equal(page.el('results').hidden, false);
    assert.equal(page.el('setup').hidden, true);
    assert.equal(page.el('stage').hidden, true);

    assert.match(
        page.el('summary').textContent,
        /^discrete nvidia, windows, chrome 131, 144 Hz\. 15 runs, 3 groups skipped\./
    );
    const table = text(page.el('table'));
    assert.match(table, /milk008\.milk\s+1080p\s+7\.0 \/ 7\.0 \/ 7\.0 ms, 0\.0% dropped, CPU 2\.0, GPU 4\.0/);
    assert.match(table, /orbital_rave_gyroid\.milk\s+4k\s+40\.0 \/ 40\.0 \/ 40\.0 ms, 100\.0% dropped/);
    const cells = page.el('table').children[0].children.flatMap((row) => row.children);
    assert.equal(cells.filter((cell) => cell.className === 'pass').length, 10);
    assert.equal(cells.filter((cell) => cell.className === 'fail').length, 5);
    assert.match(text(page.el('notes')), /Skipped webgpu-1080p-8: no WebGPU build of this version/);

    const record = JSON.parse(page.el('json').value);
    assert.equal(record.schema, 'projectm.frame-budget/1');
    assert.equal(record.presets.length, 15);
    // Nothing that names the machine: no user agent, no renderer string.
    assert.doesNotMatch(page.el('json').value, /Mozilla|ANGLE|GeForce/);

    assert.match(text(page.el('advice')), /Would store: WebGL 2, canvas capped at 1\.3x, starting on quality tier 0\./);
    assert.equal(page.el('optimise').disabled, false);
    assert.equal(page.windowRef.localStorage.values.size, 0, 'nothing is stored until asked');
    page.el('optimise').onclick();
    assert.deepEqual(Object.fromEntries(page.windowRef.localStorage.values), {
        gpu: 'webgl',
        maxDpr: '1.3',
        meshQuality: 'high',
    });
    page.el('forget').onclick();
    assert.equal(page.windowRef.localStorage.values.size, 0);

    page.el('copy').onclick();
    await Promise.resolve();
    assert.equal(page.copied[0], page.el('json').value);

    page.el('again').onclick();
    assert.equal(page.windowRef.sessionStorage.getItem(BENCHMARK_STORAGE_KEY), null);
    assert.equal(page.windowRef.location.reloads, 1);
});

test('a stored cap is removed when the device no longer needs one', async () => {
    const all = finished();
    const page = fakePage({
        session: {
            [BENCHMARK_STORAGE_KEY]: JSON.stringify({
                ...all,
                environment: { ...environment, screen: { width: 1920, height: 1080, devicePixelRatio: 1 } },
            }),
        },
        local: { maxDpr: '0.75', unrelated: 'kept' },
    });
    await bootBenchmarkPage(page.documentRef, page.windowRef);
    page.el('optimise').onclick();
    assert.deepEqual(Object.fromEntries(page.windowRef.localStorage.values), {
        unrelated: 'kept',
        gpu: 'webgl',
        meshQuality: 'high',
    });
});

test('a run with nothing to go by cannot be stored', async () => {
    const progress = skipBackend(
        skipBackend(createProgress({ groups: buildGroups(), environment }), 'webgl', 'x'),
        'webgpu',
        'y'
    );
    const page = fakePage({ session: { [BENCHMARK_STORAGE_KEY]: JSON.stringify(progress) } });
    await bootBenchmarkPage(page.documentRef, page.windowRef);
    assert.equal(page.el('optimise').disabled, true);
    assert.match(text(page.el('advice')), /nothing to go by/);
});
