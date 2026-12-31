// Message protocol of the floating remote: the page the visualizer opens as
// projectm-remote.html (html/projectm-remote.ts) and the listener the
// visualizer's shell runs (html/projectm-remote-listener.ts).
//
// Types only (@projectm/types/remote), like render-worker.ts. The two sides are
// separate pages that share nothing but a BroadcastChannel, so this file is the
// only place the wire format is written down. Each side posts through a
// function typed with the union it sends (RemoteToVisualizerMessage,
// VisualizerToRemoteMessage); a renamed field or an unknown message type is a
// build error rather than a message that goes nowhere. The runtime half — the
// channel name, the version, the validators — is html/projectm-remote-protocol.ts.
//
// Pairing. A remote controls one visualizer. The visualizer picks an instance id
// when it boots and opens the remote as `projectm-remote.html?target=<id>`;
// every message in both directions carries that id as `target`, and a page
// ignores any other. BroadcastChannel is the transport, so every open page of
// the origin hears every message — the `target` is what keeps a remote opened
// from one tab from driving the others.
//
// Commands. The visualizer offers the remote a list of command descriptors
// (html/projectm-commands.ts is the one registry the keyboard shortcuts, the
// panel buttons and the remote all run through); the remote draws a control for
// each: a button, a toggle, a slider or a text box, from its `arg`.
//
// Traffic. Nothing is sent while no remote is open. The remote's HELLO is the
// only heartbeat: the visualizer answers each one with WELCOME (the commands it
// offers and its state), and pushes STATE only when the state changes and only
// while a remote has said HELLO recently.

/** The wire version. A message with another `v` is ignored by both sides. */
export type RemoteProtocolVersion = 1;

/** The one channel both pages open. */
export type RemoteChannelName = 'projectm-remote-channel';

/** How the remote groups its controls, in this order. */
export type RemoteCommandGroup =
    'preset' | 'mashup' | 'view' | 'capture' | 'audio' | 'panel' | 'effects' | 'rhythm' | 'performance';

/** The value a command takes, and so the control the remote draws for it. */
export type RemoteCommandArg =
    /** A slider. The remote sends the value as a number within `min..max`. */
    | { kind: 'number'; min: number; max: number; step: number }
    /** A text box with the command's label as its button. The remote sends the text. */
    | { kind: 'text'; placeholder: string }
    /**
     * A list to pick from, with the command's label as its button. The remote sends
     * the picked option's value. Run without one (a panel button, a key), the page asks.
     */
    | { kind: 'choice'; options: { value: number; label: string }[] };

/** What a CMD carries to a command with an `arg`. */
export type RemoteCommandValue = number | string;

/** What the remote knows about a command: enough to draw its button. */
export interface RemoteCommandDescriptor {
    /** The id a CMD names. Only ids the visualizer lists in WELCOME run. */
    id: string;
    label: string;
    group: RemoteCommandGroup;
    /**
     * The command needs a user gesture in the visualizer's own window
     * (requestFullscreen(), AudioContext.resume(), window.open()), which a
     * BroadcastChannel message cannot carry. The visualizer shows a one-click
     * prompt that runs it; the remote shows "waiting for a click".
     */
    needsGesture: boolean;
    /** Completes "Tap to …" on that prompt ("go fullscreen"). Required when needsGesture. */
    gestureHint?: string;
    /**
     * The boolean {@link RemoteState} member this command toggles. The remote
     * draws its button as pressed while that member is true.
     */
    toggles?: RemoteToggleKey;
    /** The command takes a value: absent for a plain button. */
    arg?: RemoteCommandArg;
}

/** The boolean members of {@link RemoteState} a command can toggle. */
export type RemoteToggleKey = 'locked' | 'flashLimit' | 'switchOnBars' | 'recording';

/** The visualizer's state the remote shows. */
export interface RemoteState {
    locked: boolean;
    /** The temporal flash limiter (docs/FLASH_LIMITER.md). */
    flashLimit: boolean;
    /** Presets switch on bars of the music rather than on the timer (docs/AUDIO_PIPELINE.md). */
    switchOnBars: boolean;
    /** A clip is being recorded (docs/HOST_LAYER.md "Recording a clip"). Absent from a page that predates it. */
    recording?: boolean;
    /** The last value each slider command set, by command id; a slider with no entry is unset. */
    values: Record<string, number>;
    /** The preset on screen, from the page's `pm:preset-loaded` event; null before the first. */
    preset: { name: string; path: string } | null;
}

interface RemoteEnvelope {
    v: RemoteProtocolVersion;
    /** The visualizer instance this message is to or from. */
    target: string;
}

// ---- Remote → visualizer ----------------------------------------------------------

/** "I am here": sent on load and every few seconds; answered with WELCOME. */
export interface RemoteHelloMessage extends RemoteEnvelope {
    type: 'HELLO';
    from: 'remote';
}

/** "I am closing": the visualizer stops pushing state and drops any pending prompt. */
export interface RemoteByeMessage extends RemoteEnvelope {
    type: 'BYE';
    from: 'remote';
}

/** Run a command. `id` is the remote's own counter; the ACK repeats it. */
export interface RemoteCommandMessage extends RemoteEnvelope {
    type: 'CMD';
    from: 'remote';
    id: number;
    command: string;
    /** For a command with an `arg`; the visualizer checks it against the descriptor. */
    arg?: RemoteCommandValue;
}

export type RemoteToVisualizerMessage = RemoteHelloMessage | RemoteByeMessage | RemoteCommandMessage;

// ---- Visualizer → remote ----------------------------------------------------------

/** The answer to HELLO: what the visualizer offers, and its state right now. */
export interface RemoteWelcomeMessage extends RemoteEnvelope {
    type: 'WELCOME';
    from: 'main';
    commands: RemoteCommandDescriptor[];
    state: RemoteState;
}

/** The state changed (a preset loaded, the lock flipped). Only sent while a remote is attached. */
export interface RemoteStateMessage extends RemoteEnvelope {
    type: 'STATE';
    from: 'main';
    state: RemoteState;
}

/**
 * What became of a CMD. A command that needs a gesture is first acknowledged
 * `needs-gesture`, then `done` (or `failed`) when the visualizer's user clicks
 * the prompt, or `rejected` when the prompt is replaced or dismissed.
 */
export type RemoteCommandStatus = 'done' | 'needs-gesture' | 'rejected' | 'failed';

export interface RemoteAckMessage extends RemoteEnvelope {
    type: 'ACK';
    from: 'main';
    id: number;
    command: string;
    status: RemoteCommandStatus;
    /** Why a command was `rejected` or `failed`, in words the remote can show ("No preset matches “x”"). */
    message?: string;
}

export type VisualizerToRemoteMessage = RemoteWelcomeMessage | RemoteStateMessage | RemoteAckMessage;

export type RemoteMessage = RemoteToVisualizerMessage | VisualizerToRemoteMessage;
