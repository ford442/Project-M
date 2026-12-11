// The external-PCM wire protocol, checked from both sides, the way
// projectm-render-worker.test.mjs checks the render worker's.
//
// packages/types/src/external-pcm.ts declares the union of messages. Each
// member must be posted by a sender and handled by the receiver, and a message
// a real sender builds must be accepted by the real receiver: a type renamed on
// one side is a red test here, not PCM that silently stops arriving.
//
// Run with: node --test tests/web/external-pcm-protocol.test.mjs

import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';

import { createPcmTestSender } from '../../html/projectm-pcm-test-sender.js';
import { PCM_BRIDGE_PRODUCER, createPcmSender } from '../../html/projectm-pcm-bridge.js';
import {
    asExternalPcmMessage,
    resetExternalPcmStateForTests,
    setupExternalAudioReceiver,
} from '../../html/projectm-external-pcm.js';
import { acceptExternalPcmChunk, getExternalPcmStats } from '../../html/projectm-external-pcm-ingress.js';

const read = (path) => readFileSync(new URL(`../../${path}`, import.meta.url), 'utf8');
const TYPES = read('packages/types/src/external-pcm.ts');
const SENDERS = {
    'html/projectm-pcm-bridge.ts': read('html/projectm-pcm-bridge.ts'),
    'html/projectm-pcm-test-sender.ts': read('html/projectm-pcm-test-sender.ts'),
};
const RECEIVER = read('html/projectm-external-pcm.ts');

/** Members of `export type ExternalPcmWireMessage = A | B;` and each one's `type` discriminant. */
function declaredMessageTypes() {
    const union = /export type ExternalPcmWireMessage =([^;]+);/.exec(TYPES);
    assert.ok(union, 'ExternalPcmWireMessage should be declared in packages/types/src/external-pcm.ts');
    return union[1]
        .split('|')
        .map((part) => part.trim())
        .filter(Boolean)
        .map((name) => {
            const match = new RegExp(`export interface ${name}(?: extends [\\w, ]+)? \\{[^}]*?type: '([^']+)'`, 's').exec(TYPES);
            assert.ok(match, `${name} should declare a string literal 'type'`);
            return match[1];
        });
}

test('the declared union is what the test expects (guards the parsing itself)', () => {
    assert.deepEqual(declaredMessageTypes().sort(), ['pcm']);
});

test('both sides cover every message type declared in the wire protocol', () => {
    for (const type of declaredMessageTypes()) {
        const posters = Object.entries(SENDERS).filter(([, source]) => source.includes(`type: '${type}'`));
        assert.ok(posters.length > 0, `no sender posts a '${type}' message`);
        assert.ok(
            RECEIVER.includes(`=== '${type}'`),
            `projectm-external-pcm.ts has no handler for the '${type}' message`
        );
    }
});

test('no sender posts a type the union does not declare', () => {
    const declared = new Set(declaredMessageTypes());
    for (const [file, source] of Object.entries(SENDERS)) {
        // Object literals typed as the message: `{ type: 'x', buffer, ...`.
        for (const match of source.matchAll(/\{ type: '([^']+)', buffer/g)) {
            assert.ok(declared.has(match[1]), `${file} posts an undeclared '${match[1]}' message`);
        }
    }
});

test('the receiver reads only type:"pcm" objects', () => {
    const chunk = { type: 'pcm', buffer: new Float32Array(2), channels: 1 };
    assert.equal(asExternalPcmMessage(chunk), chunk);
    for (const other of [null, undefined, 'pcm', 3, {}, { type: 'other' }, []]) {
        assert.equal(asExternalPcmMessage(other), null);
    }
});

test('what the bridge posts, the receiver accepts and feeds (tagged, with seq)', () => {
    resetExternalPcmStateForTests();
    const fed = [];
    const receiver = setupExternalAudioReceiver({ onFeed: (buffer, channels, sampleRate) => void fed.push({ channels, sampleRate, length: buffer.length }) });
    try {
        const posted = [];
        createPcmSender({ target: { postMessage: (message) => posted.push(message) } })(new Float32Array([0.5, -0.5, 0.25, -0.25]), 2, 48000);
        const message = asExternalPcmMessage(posted[0]);
        assert.ok(message, 'the receiver recognises the bridge message');
        assert.equal(message.producer, PCM_BRIDGE_PRODUCER);
        assert.equal(message.seq, 1);
        assert.equal(acceptExternalPcmChunk(message, 'postMessage'), true);
        receiver.feedPCMToModule(message.buffer, message.channels, message.sampleRate);
        assert.deepEqual(fed, [{ channels: 2, sampleRate: 48000, length: 4 }]);
        assert.equal(getExternalPcmStats().lastProducer, PCM_BRIDGE_PRODUCER);
    } finally {
        receiver.close();
        resetExternalPcmStateForTests();
    }
});

test('what the test sender posts is a valid untagged mono message', async () => {
    resetExternalPcmStateForTests();
    const posted = [];
    let frame = null;
    const opener = { postMessage: (message) => posted.push(message) };
    const windowRef = {
        opener,
        parent: null,
        navigator: {},
        AudioContext: class {
            createAnalyser() {
                return {
                    fftSize: 0,
                    smoothingTimeConstant: 0,
                    getFloatTimeDomainData: (buf) => buf.fill(0.5),
                };
            }
            createOscillator() {
                return { type: '', frequency: {}, connect() {}, start() {} };
            }
            createGain() {
                return { gain: {}, connect() {} };
            }
            createBiquadFilter() {
                return { type: '', frequency: {}, connect() {} };
            }
            close() {
                return Promise.resolve();
            }
        },
        requestAnimationFrame: (callback) => {
            frame = callback;
            return 1;
        },
        cancelAnimationFrame() {},
    };
    const realChannel = globalThis.BroadcastChannel;
    globalThis.BroadcastChannel = class {
        postMessage() {}
        close() {}
    };
    const sender = createPcmTestSender({ windowRef });
    try {
        await sender.start(false);
        frame();
        const message = asExternalPcmMessage(posted[0]);
        assert.ok(message, 'the receiver recognises the test sender message');
        assert.equal(message.channels, 1);
        assert.equal(message.producer, undefined, 'untagged, like the player bundle');
        assert.equal(acceptExternalPcmChunk(message, 'postMessage'), true);
    } finally {
        sender.stop();
        globalThis.BroadcastChannel = realChannel;
        resetExternalPcmStateForTests();
    }
});
