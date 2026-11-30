// @ts-check
// Node typings are not installed; keep these local types limited to the APIs used here.
// @ts-expect-error No Node declarations in the browser workspace.
import nodeAssert from 'node:assert/strict';
// @ts-expect-error No Node declarations in the browser workspace.
import nodeTest from 'node:test';
import { OBSERVED_ATTRIBUTES } from '../../html/projectm-element-attributes.js';

/** @type {{ ok(value: unknown, message?: string): asserts value }} */
const assert = nodeAssert;
/** @type {(name: string, fn: () => void | Promise<void>) => Promise<void>} */
const test = nodeTest;

void test('project-m-visualizer exposes expected attributes', () => {
    assert.ok(OBSERVED_ATTRIBUTES.includes('preset-url'));
    assert.ok(OBSERVED_ATTRIBUTES.includes('audio-source'));
    assert.ok(OBSERVED_ATTRIBUTES.includes('external-pcm-origins'));
    assert.ok(OBSERVED_ATTRIBUTES.includes('transparent'));
    assert.ok(OBSERVED_ATTRIBUTES.includes('target-fps'));
    assert.ok(OBSERVED_ATTRIBUTES.includes('mesh-quality'));
});

void test('OBSERVED_ATTRIBUTES is a non-empty attribute list', () => {
    assert.ok(OBSERVED_ATTRIBUTES.length >= 8);
});
