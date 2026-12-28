// Preset header comments as the manifest builders read them (docs/PRESET_METADATA.md).
import test from 'node:test';
import assert from 'node:assert/strict';

import { deriveLabel, parseHeaderMetadata } from '../../scripts/preset_metadata.mjs';

test('the feedback comment is metadata, and never the preset’s label', () => {
    const preset = '// feedback: 8bit\n// Paint Spill\nMILKDROP_PRESET_VERSION=201\n// feedback: 16bit\n';
    assert.equal(parseHeaderMetadata(preset).feedback, '8bit');
    assert.equal(deriveLabel(preset, 'spill.milk'), 'Paint Spill');
    assert.equal(deriveLabel('// feedback: 8bit\n[preset00]\n', 'spill.milk'), 'spill');
});

test('only 8bit is a value, in any case', () => {
    assert.equal(parseHeaderMetadata('// Feedback:  8BIT\n').feedback, '8bit');
    assert.equal(parseHeaderMetadata('// feedback: 16bit\n').feedback, null);
    assert.equal(parseHeaderMetadata('// tags: feedback, slow\n').feedback, null);
});
