// Validation and input-gain processing shared by the external PCM feed paths.

import { createLogger } from './projectm-log.js';

const logger = createLogger('external-pcm-preprocess');
const GAIN_STORAGE_KEYS = ['externalPcmGain'];
const DEFAULT_EXTERNAL_PCM_GAIN = 1.0;
let configuredGain = DEFAULT_EXTERNAL_PCM_GAIN;

/** @param {number} gain */
export function setExternalPcmGain(gain) {
    configuredGain = Number.isFinite(gain) && gain > 0 ? gain : DEFAULT_EXTERNAL_PCM_GAIN;
    return configuredGain;
}

function externalPcmGain() {
    let gain = configuredGain;
    try {
        for (const key of GAIN_STORAGE_KEYS) {
            const raw = localStorage.getItem(key);
            if (raw === null || raw === '') continue;
            const parsed = Number(raw);
            if (Number.isFinite(parsed) && parsed > 0) {
                gain = parsed;
                break;
            }
        }
    } catch (_) {
        // localStorage unavailable; fall back to the configured/default gain.
    }
    return Number.isFinite(gain) && gain > 0 ? gain : DEFAULT_EXTERNAL_PCM_GAIN;
}

/**
 * Apply gain without mutating the caller's buffer; unity gain needs no copy.
 * The entire chunk is retained for the PCM ring.
 * @param {Float32Array} buffer
 * @param {number} samplesPerChannel
 * @returns {{ samples: Float32Array; samplesPerChannel: number }}
 */
export function preprocessExternalPcm(buffer, samplesPerChannel) {
    const gain = externalPcmGain();
    if (gain === 1) {
        return { samples: buffer, samplesPerChannel };
    }

    const scaled = new Float32Array(buffer.length);
    for (let i = 0; i < buffer.length; i++) {
        scaled[i] = buffer[i] * gain;
    }
    return { samples: scaled, samplesPerChannel };
}

/**
 * @param {unknown} buffer
 * @param {number} [channels]
 * @param {number} [sampleRate]
 * @returns {{ buffer: Float32Array; channels: number; sampleRate: number | undefined; samplesPerChannel: number } | null}
 */
export function normalizePcmPayload(buffer, channels, sampleRate) {
    if (!(buffer instanceof Float32Array)) {
        logger.debug('ignored non-Float32Array payload');
        return null;
    }

    const normalizedChannels = channels === 1 ? 1 : 2;
    if (channels !== undefined && channels !== 1 && channels !== 2) {
        logger.debug('invalid channels value; defaulting to stereo:', channels);
    }

    if (normalizedChannels === 2 && (buffer.length % 2) !== 0) {
        logger.debug('rejected odd-length stereo payload:', buffer.length);
        return null;
    }

    const samplesPerChannel = normalizedChannels === 1 ? buffer.length : buffer.length / 2;
    if (samplesPerChannel <= 0) return null;

    return { buffer, channels: normalizedChannels, sampleRate, samplesPerChannel };
}

/** @param {Float32Array} buffer */
export function logExternalPcmRms(buffer) {
    let sumSquares = 0;
    for (let i = 0; i < buffer.length; i++) sumSquares += buffer[i] * buffer[i];
    const rms = buffer.length > 0 ? Math.sqrt(sumSquares / buffer.length) : 0;
    let peak = 0;
    for (let i = 0; i < buffer.length; i++) {
        const abs = Math.abs(buffer[i]);
        if (abs > peak) peak = abs;
    }
    logger.debug('chunk RMS', {
        rms: rms.toFixed(4),
        peak: peak.toFixed(4),
        gain: externalPcmGain(),
        samples: buffer.length
    });
}
