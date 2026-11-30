import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';
import { ProjectMContextControls, emitContextEvent } from '../../html/context/controls.js';
import { listHtmlTsModules } from '../../scripts/html-ts-modules.mjs';

test('controls remains a compact TypeScript module emitted at the existing entry point', () => {
    const modules = listHtmlTsModules();
    for (const name of ['controls', 'rhythm-controls']) {
        assert.ok(modules.some(({ ts, js }) => ts === `context/${name}.ts` && js === `context/${name}.js`));
        const source = readFileSync(new URL(`../../html/context/${name}.ts`, import.meta.url), 'utf8');
        assert.ok(source.replace(/\n$/, '').split('\n').length < 700, `${name}.ts must stay below 700 lines`);
    }
});

test('extracted rhythm controls use each context’s transport', () => {
    const first = new ProjectMContextControls();
    const second = new ProjectMContextControls();
    const calls = [];
    first.transport = { supports: () => true, callVoid: (...args) => calls.push(args) };
    first.setRhythmHint(120);
    second.setRhythmHint(180);
    assert.deepEqual(calls, [['setRhythmHint', 120]]);
});

test('control events belong to each context and unsubscribe only once', () => {
    const first = new ProjectMContextControls();
    const second = new ProjectMContextControls();
    const received = [];
    const unsubscribe = first.on('ready', (detail) => received.push(detail));

    emitContextEvent(second, 'ready', 'other');
    emitContextEvent(first, 'ready', 'first');
    unsubscribe();
    unsubscribe();
    emitContextEvent(first, 'ready', 'after unsubscribe');

    assert.deepEqual(received, ['first']);
});
