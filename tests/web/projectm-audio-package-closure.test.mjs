import assert from 'node:assert/strict';
import { existsSync, readFileSync } from 'node:fs';
import test from 'node:test';

test('the package includes both extracted audio modules in its graph and declarations', () => {
    const root = new URL('../../packages/web/', import.meta.url);
    const metafile = JSON.parse(readFileSync(new URL('build-metafile.json', root), 'utf8'));
    for (const name of ['projectm-worklet-safety-net', 'projectm-external-pcm-preprocess']) {
        assert.ok(metafile.inputs[`staging/${name}.js`], `${name} missing from bundle graph`);
        assert.ok(existsSync(new URL(`dist/types/staging/${name}.d.ts`, root)), `${name} declaration missing`);
    }
});
