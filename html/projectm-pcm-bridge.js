// GENERATED from projectm-pcm-bridge.ts by scripts/build_html_ts.mjs — do not edit.
// Edit the .ts, then run `npm run build:html` (CI: npm run check:html-build).
import { createLogger } from './projectm-log.js';
import { resolveLocationParams } from './projectm-params.js';
const logger = createLogger('pcm-bridge');
export const AUDIO_CHANNEL_NAME = 'projectm-audio';
export function resolveFeedTarget(win) {
    if (win.opener && win.opener !== win) return win.opener;
    if (win.parent && win.parent !== win) return win.parent;
    return null;
}
export function isProjectMFeederMode(win) {
    if (resolveLocationParams(win).projectm) return true;
    if (win.name === 'flac-player') return true;
    if (win.name === 'mod-player') return true;
    return !!resolveFeedTarget(win);
}
export const PCM_BRIDGE_PRODUCER = 'projectm-flac-bridge';
export const DEFAULT_BLOCK_FRAMES = 1024;
export const CAPTURE_PROCESSOR_NAME = 'projectm-pcm-bridge-capture';
export const CAPTURE_PROCESSOR_SOURCE = `
class ProjectMPcmBridgeCapture extends AudioWorkletProcessor {
  constructor(options) {
    super();
    const opts = (options && options.processorOptions) || {};
    this.blockFrames = Math.max(128, opts.blockFrames | 0 || ${DEFAULT_BLOCK_FRAMES});
    this.block = new Float32Array(this.blockFrames * 2);
    this.pos = 0;
    this.loud = false;
  }
  process(inputs) {
    const input = inputs[0];
    if (!input || input.length === 0) return true;
    const left = input[0];
    const right = input.length > 1 ? input[1] : input[0];
    for (let i = 0; i < left.length; i++) {
      const l = left[i];
      const r = right[i];
      if (l !== 0 || r !== 0) this.loud = true;
      this.block[this.pos * 2] = l;
      this.block[this.pos * 2 + 1] = r;
      if (++this.pos === this.blockFrames) {
        if (this.loud) {
          const out = this.block;
          this.port.postMessage(out, [out.buffer]);
          this.block = new Float32Array(this.blockFrames * 2);
        }
        this.pos = 0;
        this.loud = false;
      }
    }
    return true;
  }
}
registerProcessor('${CAPTURE_PROCESSOR_NAME}', ProjectMPcmBridgeCapture);
`;
export function interleaveStereo(inputBuffer) {
    const frames = inputBuffer.length;
    if (!frames || !inputBuffer.numberOfChannels) return null;
    const left = inputBuffer.getChannelData(0);
    const right = inputBuffer.numberOfChannels > 1 ? inputBuffer.getChannelData(1) : left;
    const out = new Float32Array(frames * 2);
    let loud = false;
    for (let i = 0; i < frames; i++) {
        const l = left[i] ?? 0;
        const r = right[i] ?? 0;
        if (l !== 0 || r !== 0) loud = true;
        out[i * 2] = l;
        out[i * 2 + 1] = r;
    }
    return loud ? out : null;
}
export function createPcmSender({ target, broadcastChannel = null, producer = PCM_BRIDGE_PRODUCER } = {}) {
    let seq = 0;
    return function send(buffer, channels, sampleRate) {
        seq += 1;
        const msg = { type: 'pcm', buffer, channels, sampleRate, producer, seq };
        if (target && typeof target.postMessage === 'function') {
            try {
                target.postMessage(msg, '*', [buffer.buffer]);
            } catch {
                try {
                    target.postMessage(msg, '*');
                } catch (retryError) {
                    logger.debug('postMessage failed (non-fatal):', retryError);
                }
            }
            return;
        }
        if (broadcastChannel) {
            try {
                broadcastChannel.postMessage(msg);
            } catch (error) {
                logger.debug('BroadcastChannel post failed (non-fatal):', error);
            }
        }
    };
}
export function installProjectMPcmBridge({
    windowRef = typeof window !== 'undefined' ? window : void 0,
    audioNodeProto,
    broadcastChannelCtor,
    audioWorkletNodeCtor,
    blobCtor,
    createObjectURL,
    blockFrames = DEFAULT_BLOCK_FRAMES,
    channelName = AUDIO_CHANNEL_NAME,
    force = false,
} = {}) {
    const noop = { installed: false, uninstall() {}, stats: () => null };
    if (!windowRef) return noop;
    if (!force && !isProjectMFeederMode(windowRef)) return noop;
    const proto = audioNodeProto || (windowRef.AudioNode && windowRef.AudioNode.prototype);
    if (!proto || typeof proto.connect !== 'function') {
        logger.debug('AudioNode.connect unavailable; bridge inactive');
        return noop;
    }
    const target = resolveFeedTarget(windowRef);
    const BC = broadcastChannelCtor || windowRef.BroadcastChannel;
    let broadcastChannel = null;
    if (!target && typeof BC === 'function') {
        try {
            broadcastChannel = new BC(channelName);
        } catch (error) {
            logger.debug('BroadcastChannel unavailable:', error);
        }
    }
    const rawSend = createPcmSender({ target, broadcastChannel });
    const counters = { blocks: 0, frames: 0, sampleRate: 0, captureKind: 'none' };
    let active = true;
    const send = (buffer, sampleRate) => {
        if (!active) return;
        counters.blocks += 1;
        counters.frames += buffer.length >> 1;
        counters.sampleRate = sampleRate;
        rawSend(buffer, 2, sampleRate);
    };
    const WorkletNode = audioWorkletNodeCtor || windowRef.AudioWorkletNode;
    const BlobCtor = blobCtor || windowRef.Blob;
    const hostUrl = windowRef.URL;
    const makeUrl =
        createObjectURL ||
        (hostUrl && hostUrl.createObjectURL ? (blob) => hostUrl.createObjectURL?.(blob) ?? '' : null);
    let processorUrl = null;
    function captureModuleUrl() {
        if (processorUrl) return processorUrl;
        if (typeof BlobCtor !== 'function' || typeof makeUrl !== 'function') return null;
        processorUrl = makeUrl(new BlobCtor([CAPTURE_PROCESSOR_SOURCE], { type: 'application/javascript' }));
        return processorUrl;
    }
    const originalConnect = proto.connect;
    const ownNodes = /* @__PURE__ */ new WeakSet();
    const tapsByContext = /* @__PURE__ */ new WeakMap();
    const taps = [];
    function attachScriptProcessor(context, input, sink) {
        if (typeof context.createScriptProcessor !== 'function') return null;
        const processor = context.createScriptProcessor(blockFrames, 2, 2);
        ownNodes.add(processor);
        processor.onaudioprocess = (event) => {
            const block = interleaveStereo(event.inputBuffer);
            if (block) send(block, context.sampleRate);
        };
        originalConnect.call(input, processor);
        originalConnect.call(processor, sink);
        counters.captureKind = 'script-processor';
        return processor;
    }
    async function attachWorklet(context, input, sink, tap) {
        const url = captureModuleUrl();
        if (!url || typeof WorkletNode !== 'function' || !context.audioWorklet) {
            throw new Error('AudioWorklet unavailable');
        }
        await context.audioWorklet.addModule(url);
        if (!active || tap.closed) return null;
        const node = new WorkletNode(context, CAPTURE_PROCESSOR_NAME, {
            numberOfInputs: 1,
            numberOfOutputs: 1,
            outputChannelCount: [1],
            processorOptions: { blockFrames },
        });
        ownNodes.add(node);
        node.port.onmessage = (event) => {
            if (event.data instanceof Float32Array) send(event.data, context.sampleRate);
        };
        originalConnect.call(input, node);
        originalConnect.call(node, sink);
        counters.captureKind = 'audio-worklet';
        return node;
    }
    function ensureTap(context) {
        const existing = tapsByContext.get(context);
        if (existing) return existing;
        const input = context.createGain();
        ownNodes.add(input);
        try {
            input.channelCount = 2;
            input.channelCountMode = 'explicit';
            input.channelInterpretation = 'speakers';
        } catch {}
        const sink = context.createGain();
        ownNodes.add(sink);
        sink.gain.value = 0;
        originalConnect.call(sink, context.destination);
        const tap = { context, input, sink, node: null, closed: false };
        tapsByContext.set(context, input);
        taps.push(tap);
        attachWorklet(context, input, sink, tap).then(
            (node) => {
                tap.node = node;
            },
            (error) => {
                if (!active || tap.closed) return;
                logger.debug('AudioWorklet capture unavailable, using ScriptProcessor:', error);
                tap.node = attachScriptProcessor(context, input, sink);
            }
        );
        return input;
    }
    const patchedConnect = function patchedConnect2(...args) {
        const result = originalConnect.apply(this, args);
        try {
            const destination = args[0];
            const context = this.context;
            if (context && destination && destination === context.destination && !ownNodes.has(this)) {
                originalConnect.call(this, ensureTap(context));
            }
        } catch (error) {
            logger.debug('tap connect failed (non-fatal):', error);
        }
        return result;
    };
    proto.connect = patchedConnect;
    return {
        installed: true,
        stats: () => ({ ...counters }),
        uninstall() {
            active = false;
            proto.connect = originalConnect;
            for (const tap of taps) {
                tap.closed = true;
                for (const node2 of [tap.node, tap.input, tap.sink]) {
                    if (node2 && typeof node2.disconnect === 'function') {
                        try {
                            node2.disconnect();
                        } catch {}
                    }
                }
                const node = tap.node;
                if (node && node.port) node.port.onmessage = null;
                if (node) node.onaudioprocess = null;
            }
            taps.length = 0;
            if (broadcastChannel) {
                try {
                    broadcastChannel.close();
                } catch {}
                broadcastChannel = null;
            }
        },
    };
}
