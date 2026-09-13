// src/events.ts
var Emitter = class {
  #handlers = /* @__PURE__ */ new Map();
  on(event, handler) {
    let handlers = this.#handlers.get(event);
    if (!handlers) {
      handlers = /* @__PURE__ */ new Set();
      this.#handlers.set(event, handlers);
    }
    handlers.add(handler);
    let active = true;
    return () => {
      if (!active) return;
      active = false;
      this.off(event, handler);
    };
  }
  /** Subscribe until the first time the event fires. */
  once(event, handler) {
    const unsubscribe = this.on(event, (payload) => {
      unsubscribe();
      handler(payload);
    });
    return unsubscribe;
  }
  off(event, handler) {
    const handlers = this.#handlers.get(event);
    if (!handlers) return;
    handlers.delete(handler);
    if (handlers.size === 0) this.#handlers.delete(event);
  }
  emit(...args) {
    const [event, payload] = args;
    const handlers = this.#handlers.get(event);
    if (!handlers) return;
    for (const handler of [...handlers]) {
      try {
        ;
        handler(payload);
      } catch (error) {
        console.error(`Error in "${String(event)}" handler:`, error);
      }
    }
  }
  removeAllListeners(event) {
    if (event === void 0) this.#handlers.clear();
    else this.#handlers.delete(event);
  }
  listenerCount(event) {
    return this.#handlers.get(event)?.size ?? 0;
  }
};

// src/iframe-loader.ts
var IFRAME_API_URL = "https://www.youtube.com/iframe_api";
var pending = /* @__PURE__ */ new WeakMap();
function isReady(host) {
  return typeof host.YT?.Player === "function";
}
function loadIframeApi(options = {}) {
  const host = options.host ?? globalThis;
  if (isReady(host)) return Promise.resolve(host.YT);
  const existing = pending.get(host);
  if (existing) return existing;
  const promise = new Promise((resolve, reject) => {
    const document = host.document;
    if (!document || typeof document.createElement !== "function") {
      reject(
        new Error(
          "The YouTube IFrame Player API needs a browser document. Create the player in a client-side effect, not during server rendering."
        )
      );
      return;
    }
    let settled = false;
    const timeoutMs = options.timeoutMs ?? 15e3;
    const timer = timeoutMs > 0 ? setTimeout(() => {
      if (settled) return;
      settled = true;
      pending.delete(host);
      reject(
        new Error(
          `The YouTube IFrame Player API did not load within ${timeoutMs}ms. It may be blocked by a content blocker or a network policy.`
        )
      );
    }, timeoutMs) : void 0;
    const finish = (action) => {
      if (settled) return;
      settled = true;
      if (timer !== void 0) clearTimeout(timer);
      action();
    };
    const previous = host.onYouTubeIframeAPIReady;
    host.onYouTubeIframeAPIReady = () => {
      previous?.();
      if (isReady(host)) finish(() => resolve(host.YT));
      else
        finish(() => {
          pending.delete(host);
          reject(new Error("The IFrame API signalled ready but exposed no YT.Player."));
        });
    };
    const script = document.createElement("script");
    script.src = options.scriptUrl ?? IFRAME_API_URL;
    script.async = true;
    script.onerror = () => {
      finish(() => {
        pending.delete(host);
        reject(
          new Error(
            `Failed to load the YouTube IFrame Player API from ${script.src}. It is commonly blocked by ad blockers and privacy extensions.`
          )
        );
      });
    };
    const parent = document.head ?? document.body;
    if (!parent) {
      finish(() => {
        pending.delete(host);
        reject(new Error("The document has no <head> or <body> to attach the API to."));
      });
      return;
    }
    parent.appendChild(script);
  });
  pending.set(host, promise);
  return promise;
}
function resetIframeApiLoader(host) {
  pending.delete(host ?? globalThis);
}

// src/music-controller.ts
var MusicController = class {
  player;
  queue;
  #emitter = new Emitter();
  #subscriptions = [];
  #restartThreshold;
  #skipUnplayable;
  #destroyed = false;
  /** Guards against an unplayable-track skip loop over a whole broken queue. */
  #consecutiveSkips = 0;
  constructor(options) {
    this.player = options.player;
    this.queue = options.queue;
    this.#restartThreshold = options.restartThresholdSeconds ?? 3;
    this.#skipUnplayable = options.skipUnplayable !== false;
    this.#subscriptions.push(
      this.player.on("play", () => {
        this.#consecutiveSkips = 0;
        this.#emitter.emit("play");
      }),
      this.player.on("pause", () => this.#emitter.emit("pause")),
      this.player.on("buffering", () => this.#emitter.emit("buffering")),
      this.player.on("statechange", (state) => this.#emitter.emit("statechange", state)),
      this.player.on("timeupdate", (payload) => this.#emitter.emit("timeupdate", payload)),
      this.player.on("volumechange", (p) => this.#emitter.emit("volumechange", p)),
      this.player.on("ended", () => {
        this.#emitter.emit("ended");
        void this.#advance({ auto: true });
      }),
      this.player.on("error", (error) => this.#handleError(error)),
      this.queue.on("change", (state) => this.#emitter.emit("queuechange", state))
    );
  }
  // --- Transport -----------------------------------------------------------
  /**
   * Play a track, or resume/start whatever the queue is pointing at.
   *
   * A track already in the queue is jumped to; a new one is inserted directly
   * after the current track, so `play()` never silently discards the queue.
   */
  async play(track) {
    if (!track) {
      const current = this.queue.current;
      if (!current) return;
      if (this.player.getVideoId() === current.id) {
        this.player.play();
        return;
      }
      await this.#load(current, true);
      return;
    }
    const target = this.queue.has(track.id) ? this.queue.jumpTo(track.id) : (this.queue.addNext(track), this.queue.next());
    if (target) await this.#load(target, true);
  }
  pause() {
    this.player.pause();
  }
  resume() {
    this.player.play();
  }
  stop() {
    this.player.stop();
  }
  /** Advance to the next track. Resolves once the load has been issued. */
  async next() {
    await this.#advance({ auto: false });
  }
  /**
   * Go back.
   *
   * Past `restartThresholdSeconds` into a track this restarts it rather than
   * skipping back, matching every other music player.
   */
  async previous() {
    if (this.player.getCurrentTime() > this.#restartThreshold) {
      this.player.seek(0);
      this.player.play();
      return;
    }
    const track = this.queue.previous();
    if (!track) {
      this.player.seek(0);
      return;
    }
    await this.#load(track, true);
  }
  seek(seconds) {
    this.player.seek(seconds);
  }
  setVolume(volume) {
    this.player.setVolume(volume);
  }
  mute() {
    this.player.mute();
  }
  unmute() {
    this.player.unmute();
  }
  // --- Modes ---------------------------------------------------------------
  setRepeat(mode) {
    this.queue.setRepeat(mode);
  }
  toggleShuffle() {
    return this.queue.toggleShuffle();
  }
  setShuffle(enabled) {
    this.queue.setShuffle(enabled);
  }
  // --- Reads ---------------------------------------------------------------
  getState() {
    const state = {
      playerState: this.player.getState(),
      currentTime: this.player.getCurrentTime(),
      duration: this.player.getDuration(),
      volume: this.player.getVolume(),
      muted: this.player.isMuted(),
      repeat: this.queue.repeat,
      shuffle: this.queue.shuffled,
      upcoming: this.queue.upcoming,
      history: this.queue.history
    };
    const current = this.queue.current;
    if (current) state.current = current;
    return state;
  }
  // --- Events --------------------------------------------------------------
  on(event, handler) {
    return this.#emitter.on(event, handler);
  }
  off(event, handler) {
    this.#emitter.off(event, handler);
  }
  /** Detach from the player and queue. Does not destroy the player itself. */
  destroy() {
    if (this.#destroyed) return;
    this.#destroyed = true;
    for (const unsubscribe of this.#subscriptions) unsubscribe();
    this.#subscriptions.length = 0;
    this.#emitter.removeAllListeners();
  }
  // --- Internals -----------------------------------------------------------
  async #advance(options) {
    if (this.#destroyed) return;
    const track = this.queue.next({ auto: options.auto });
    if (!track) {
      this.#emitter.emit("queueend");
      return;
    }
    await this.#load(track, true);
  }
  async #load(track, autoplay) {
    this.#emitter.emit("trackchange", { track });
    await this.player.load(track.id, { autoplay });
  }
  #handleError(error) {
    this.#emitter.emit("error", error);
    if (!this.#skipUnplayable) return;
    if (error.code !== "embed_not_allowed" && error.code !== "not_found") return;
    this.#consecutiveSkips++;
    if (this.#consecutiveSkips > this.queue.size) {
      this.#emitter.emit("queueend");
      return;
    }
    void this.#advance({ auto: false });
  }
};

// src/types.ts
var YT_STATE = {
  UNSTARTED: -1,
  ENDED: 0,
  PLAYING: 1,
  PAUSED: 2,
  BUFFERING: 3,
  CUED: 5
};

// src/state.ts
function toPlayerState(raw) {
  switch (raw) {
    case YT_STATE.PLAYING:
      return "playing";
    case YT_STATE.PAUSED:
      return "paused";
    case YT_STATE.ENDED:
      return "ended";
    case YT_STATE.BUFFERING:
      return "buffering";
    case YT_STATE.UNSTARTED:
    case YT_STATE.CUED:
      return "idle";
    default:
      return "idle";
  }
}
var ERROR_CODES = {
  2: {
    code: "invalid_parameter",
    message: "The request contained an invalid video id."
  },
  5: {
    code: "html5_error",
    message: "The requested content cannot be played in an HTML5 player."
  },
  100: {
    code: "not_found",
    message: "The video was not found. It may have been removed or made private."
  },
  101: {
    code: "embed_not_allowed",
    message: "The owner of this video does not allow it to be played in embedded players."
  },
  150: {
    code: "embed_not_allowed",
    message: "The owner of this video does not allow it to be played in embedded players."
  }
};
var YouTubePlayerError = class extends Error {
  code;
  /** The raw IFrame API error code, when there was one. */
  rawCode;
  videoId;
  constructor(message, options = {}) {
    super(message, options.cause !== void 0 ? { cause: options.cause } : void 0);
    this.name = "YouTubePlayerError";
    this.code = options.code ?? "unknown";
    this.rawCode = options.rawCode;
    this.videoId = options.videoId;
  }
};
function toPlayerError(rawCode, videoId) {
  const known = ERROR_CODES[rawCode];
  return new YouTubePlayerError(
    known?.message ?? `The player reported error code ${rawCode}.`,
    { code: known?.code ?? "unknown", rawCode, videoId }
  );
}

// src/player.ts
var MIN_PLAYER_SIZE = 200;
var YouTubePlayer = class {
  #emitter = new Emitter();
  #options;
  #timeUpdateIntervalMs;
  #player = null;
  #readyPromise;
  #destroyed = false;
  #state = "loading";
  #videoId = null;
  #ticker = null;
  /** Set while a load is in flight, so `stop()` cannot resurrect the old id. */
  #pendingVideoId = null;
  constructor(options) {
    this.#options = options;
    this.#timeUpdateIntervalMs = options.timeUpdateIntervalMs ?? 250;
    this.#readyPromise = this.#init();
  }
  // --- Lifecycle -----------------------------------------------------------
  async #init() {
    const api = this.#options.api ?? await loadIframeApi();
    if (this.#destroyed) return;
    await new Promise((resolve, reject) => {
      try {
        this.#player = new api.Player(this.#options.element, {
          width: this.#options.width,
          height: this.#options.height,
          playerVars: {
            enablejsapi: 1,
            playsinline: 1,
            ...this.#options.playerVars
          },
          events: {
            onReady: () => {
              if (this.#options.volume !== void 0) {
                this.setVolume(this.#options.volume);
              }
              this.#checkSize();
              this.#setState(this.#readRawState());
              resolve();
              this.#emitter.emit("ready");
            },
            onStateChange: (event) => this.#handleStateChange(event.data),
            onError: (event) => this.#handleError(event.data)
          }
        });
      } catch (error) {
        reject(
          new YouTubePlayerError("Failed to create the YouTube player.", {
            code: "load_failed",
            cause: error
          })
        );
      }
    });
  }
  /** Resolves once the underlying player exists and has signalled ready. */
  ready() {
    return this.#readyPromise;
  }
  get destroyed() {
    return this.#destroyed;
  }
  /**
   * Tear down the iframe and detach every listener.
   *
   * The instance is unusable afterwards; create a new one rather than trying to
   * revive it.
   */
  destroy() {
    if (this.#destroyed) return;
    this.#destroyed = true;
    this.#stopTicker();
    try {
      this.#player?.destroy();
    } catch {
    }
    this.#player = null;
    this.#emitter.removeAllListeners();
  }
  // --- Commands ------------------------------------------------------------
  /**
   * Attach a video.
   *
   * Resolves once the command has been issued to a ready player, not once
   * playback has begun — wait for the `playing` state if you need that.
   */
  async load(videoId, options = {}) {
    if (!videoId) {
      throw new YouTubePlayerError("load() requires a video id.", {
        code: "invalid_parameter"
      });
    }
    this.#pendingVideoId = videoId;
    this.#setState("loading");
    await this.#readyPromise;
    if (this.#destroyed || this.#pendingVideoId !== videoId) return;
    const player = this.#player;
    if (!player) return;
    const request = {
      videoId,
      ...options.startSeconds !== void 0 ? { startSeconds: options.startSeconds } : {}
    };
    if (options.autoplay) player.loadVideoById(request);
    else player.cueVideoById(request);
    this.#videoId = videoId;
    this.#pendingVideoId = null;
    this.#emitter.emit("trackchange", { videoId });
  }
  play() {
    this.#whenReady((player) => player.playVideo());
  }
  pause() {
    this.#whenReady((player) => player.pauseVideo());
  }
  stop() {
    this.#pendingVideoId = null;
    this.#whenReady((player) => player.stopVideo());
  }
  /** Seek to an absolute position in seconds. Negative values clamp to 0. */
  seek(seconds) {
    const target = Math.max(0, seconds);
    this.#whenReady((player) => {
      player.seekTo(target, true);
      this.#emitTimeUpdate();
    });
  }
  /** Set the volume, 0–1. Values outside the range are clamped. */
  setVolume(volume) {
    const clamped = Math.min(1, Math.max(0, volume));
    this.#whenReady((player) => {
      player.setVolume(Math.round(clamped * 100));
      this.#emitVolumeChange();
    });
  }
  mute() {
    this.#whenReady((player) => {
      player.mute();
      this.#emitVolumeChange();
    });
  }
  unmute() {
    this.#whenReady((player) => {
      player.unMute();
      this.#emitVolumeChange();
    });
  }
  // --- Reads ---------------------------------------------------------------
  /** Volume as 0–1. Returns 1 before the player is ready. */
  getVolume() {
    if (!this.#player) return 1;
    return Math.min(1, Math.max(0, this.#player.getVolume() / 100));
  }
  isMuted() {
    return this.#player?.isMuted() ?? false;
  }
  getCurrentTime() {
    return this.#player?.getCurrentTime() ?? 0;
  }
  /** Duration in seconds, or 0 when it is not known yet. */
  getDuration() {
    return this.#player?.getDuration() ?? 0;
  }
  getState() {
    return this.#state;
  }
  /** The currently attached video id, or null. */
  getVideoId() {
    return this.#videoId;
  }
  // --- Events --------------------------------------------------------------
  on(event, handler) {
    return this.#emitter.on(event, handler);
  }
  once(event, handler) {
    return this.#emitter.once(event, handler);
  }
  off(event, handler) {
    this.#emitter.off(event, handler);
  }
  // --- Internals -----------------------------------------------------------
  /**
   * Run a command against the player, deferring it if initialization is still
   * in flight. This is what lets `play()` stay synchronous for callers.
   */
  #whenReady(command) {
    if (this.#destroyed) return;
    if (this.#player) {
      command(this.#player);
      return;
    }
    void this.#readyPromise.then(() => {
      if (this.#destroyed || !this.#player) return;
      command(this.#player);
    });
  }
  #readRawState() {
    if (!this.#player) return "loading";
    try {
      return toPlayerState(this.#player.getPlayerState());
    } catch {
      return "idle";
    }
  }
  #handleStateChange(raw) {
    const state = toPlayerState(raw);
    this.#setState(state);
    switch (state) {
      case "playing":
        this.#startTicker();
        this.#emitter.emit("play");
        break;
      case "paused":
        this.#stopTicker();
        this.#emitter.emit("pause");
        break;
      case "ended":
        this.#stopTicker();
        this.#emitTimeUpdate();
        this.#emitter.emit("ended");
        break;
      case "buffering":
        this.#emitter.emit("buffering");
        break;
      default:
        this.#stopTicker();
        break;
    }
  }
  #handleError(raw) {
    this.#stopTicker();
    this.#setState("error");
    this.#emitter.emit("error", toPlayerError(raw, this.#videoId ?? void 0));
  }
  #setState(state) {
    if (state === this.#state) return;
    this.#state = state;
    this.#emitter.emit("statechange", state);
  }
  #startTicker() {
    if (this.#ticker !== null || this.#timeUpdateIntervalMs <= 0) return;
    this.#emitTimeUpdate();
    this.#ticker = setInterval(() => this.#emitTimeUpdate(), this.#timeUpdateIntervalMs);
  }
  #stopTicker() {
    if (this.#ticker === null) return;
    clearInterval(this.#ticker);
    this.#ticker = null;
  }
  #emitTimeUpdate() {
    if (!this.#player) return;
    this.#emitter.emit("timeupdate", {
      currentTime: this.getCurrentTime(),
      duration: this.getDuration()
    });
  }
  #emitVolumeChange() {
    this.#emitter.emit("volumechange", {
      volume: this.getVolume(),
      muted: this.isMuted()
    });
  }
  /**
   * YouTube requires a player viewport of at least 200x200 px, and recommends
   * 480x270 for 16:9. A hidden or 1x1 player is a terms violation, so say so
   * loudly rather than letting it ship.
   */
  #checkSize() {
    if (this.#options.warnOnUndersize === false) return;
    const iframe = this.#player?.getIframe?.();
    const rect = iframe?.getBoundingClientRect?.();
    if (!rect) return;
    if (rect.width === 0 && rect.height === 0) return;
    if (rect.width < MIN_PLAYER_SIZE || rect.height < MIN_PLAYER_SIZE) {
      console.warn(
        `[@vufh/youtube-player] The player viewport is ${Math.round(rect.width)}x${Math.round(rect.height)}px. YouTube requires at least ${MIN_PLAYER_SIZE}x${MIN_PLAYER_SIZE}px for embedded players.`
      );
    }
  }
};

// src/queue.ts
var Queue = class {
  #emitter = new Emitter();
  #random;
  #tracks = [];
  #position = -1;
  #repeat = "off";
  #shuffle = false;
  /** The pre-shuffle order, kept so shuffle can be switched off losslessly. */
  #unshuffled = null;
  constructor(options = {}) {
    this.#random = options.random ?? Math.random;
    this.#repeat = options.repeat ?? "off";
    if (options.tracks?.length) this.#tracks = [...options.tracks];
    if (options.shuffle) this.setShuffle(true);
  }
  // --- Reads ---------------------------------------------------------------
  get current() {
    return this.#tracks[this.#position];
  }
  get upcoming() {
    return this.#tracks.slice(this.#position + 1);
  }
  get history() {
    return this.#position <= 0 ? [] : this.#tracks.slice(0, this.#position);
  }
  /** Every track in play order, including history and the current track. */
  get tracks() {
    return [...this.#tracks];
  }
  get size() {
    return this.#tracks.length;
  }
  get isEmpty() {
    return this.#tracks.length === 0;
  }
  get repeat() {
    return this.#repeat;
  }
  get shuffled() {
    return this.#shuffle;
  }
  /** Index of the current track in play order, or -1. */
  get position() {
    return this.#position;
  }
  get state() {
    const state = {
      upcoming: this.upcoming,
      history: this.history,
      repeat: this.#repeat,
      shuffle: this.#shuffle
    };
    const current = this.current;
    if (current) state.current = current;
    return state;
  }
  // --- Mutations -----------------------------------------------------------
  /** Append to the end of the queue. */
  add(...tracks) {
    if (tracks.length === 0) return this;
    this.#tracks.push(...tracks);
    this.#unshuffled?.push(...tracks);
    this.#emitChange();
    return this;
  }
  /** Insert directly after the current track, ahead of everything queued. */
  addNext(...tracks) {
    if (tracks.length === 0) return this;
    this.#tracks.splice(this.#position + 1, 0, ...tracks);
    this.#unshuffled?.push(...tracks);
    this.#emitChange();
    return this;
  }
  /**
   * Remove a track by id.
   *
   * Removing the currently playing track leaves the cursor pointing at whatever
   * moved into its place, so the caller can decide whether to load it.
   */
  remove(trackId) {
    const index = this.#tracks.findIndex((track) => track.id === trackId);
    if (index === -1) return false;
    this.#tracks.splice(index, 1);
    if (this.#unshuffled) {
      const originalIndex = this.#unshuffled.findIndex((track) => track.id === trackId);
      if (originalIndex !== -1) this.#unshuffled.splice(originalIndex, 1);
    }
    if (index < this.#position) this.#position--;
    else if (index === this.#position) {
      this.#position = Math.min(this.#position, this.#tracks.length - 1);
    }
    this.#emitChange();
    return true;
  }
  /** Reorder within the visible play order. Out-of-range indices are clamped. */
  move(fromIndex, toIndex) {
    const last = this.#tracks.length - 1;
    if (last < 0) return false;
    const from = Math.min(Math.max(fromIndex, 0), last);
    const to = Math.min(Math.max(toIndex, 0), last);
    if (from === to) return false;
    const [moved] = this.#tracks.splice(from, 1);
    if (!moved) return false;
    this.#tracks.splice(to, 0, moved);
    if (this.#position === from) this.#position = to;
    else if (from < this.#position && to >= this.#position) this.#position--;
    else if (from > this.#position && to <= this.#position) this.#position++;
    this.#emitChange();
    return true;
  }
  clear() {
    this.#tracks = [];
    this.#unshuffled = null;
    this.#position = -1;
    this.#shuffle = false;
    this.#emitChange();
    return this;
  }
  // --- Navigation ----------------------------------------------------------
  /**
   * Advance and return the track that should now play, or `undefined` when the
   * queue is finished.
   */
  next(options = {}) {
    if (this.isEmpty) return void 0;
    if (options.auto && this.#repeat === "one") return this.current;
    if (this.#position < this.#tracks.length - 1) {
      this.#position++;
      this.#emitChange();
      return this.current;
    }
    if (this.#repeat === "all") {
      if (this.#shuffle) this.#shuffleFrom(-1);
      this.#position = 0;
      this.#emitChange();
      return this.current;
    }
    return void 0;
  }
  /** Step back and return the previous track, or `undefined` at the start. */
  previous() {
    if (this.isEmpty) return void 0;
    if (this.#position > 0) {
      this.#position--;
      this.#emitChange();
      return this.current;
    }
    if (this.#repeat === "all") {
      this.#position = this.#tracks.length - 1;
      this.#emitChange();
      return this.current;
    }
    return void 0;
  }
  /** Jump straight to a queued track. */
  jumpTo(trackId) {
    const index = this.#tracks.findIndex((track) => track.id === trackId);
    if (index === -1) return void 0;
    this.#position = index;
    this.#emitChange();
    return this.current;
  }
  has(trackId) {
    return this.#tracks.some((track) => track.id === trackId);
  }
  // --- Modes ---------------------------------------------------------------
  setRepeat(mode) {
    if (this.#repeat === mode) return this;
    this.#repeat = mode;
    this.#emitChange();
    return this;
  }
  setShuffle(enabled) {
    if (enabled === this.#shuffle) return this;
    this.#shuffle = enabled;
    if (enabled) {
      this.#unshuffled = [...this.#tracks];
      this.#shuffleFrom(this.#position);
    } else if (this.#unshuffled) {
      const current = this.current;
      this.#tracks = this.#unshuffled.filter((track) => this.#tracks.includes(track));
      this.#unshuffled = null;
      this.#position = current ? this.#tracks.findIndex((track) => track.id === current.id) : -1;
    }
    this.#emitChange();
    return this;
  }
  toggleShuffle() {
    this.setShuffle(!this.#shuffle);
    return this.#shuffle;
  }
  /** Re-shuffle the upcoming tracks without changing what is playing. */
  shuffle() {
    if (!this.#shuffle) return this.setShuffle(true);
    this.#shuffleFrom(this.#position);
    this.#emitChange();
    return this;
  }
  // --- Events --------------------------------------------------------------
  on(event, handler) {
    return this.#emitter.on(event, handler);
  }
  off(event, handler) {
    this.#emitter.off(event, handler);
  }
  // --- Internals -----------------------------------------------------------
  /** Fisher-Yates over everything after `afterIndex`. */
  #shuffleFrom(afterIndex) {
    const start = afterIndex + 1;
    for (let i = this.#tracks.length - 1; i > start; i--) {
      const j = start + Math.floor(this.#random() * (i - start + 1));
      const a = this.#tracks[i];
      const b = this.#tracks[j];
      if (a === void 0 || b === void 0) continue;
      this.#tracks[i] = b;
      this.#tracks[j] = a;
    }
  }
  #emitChange() {
    this.#emitter.emit("change", this.state);
  }
};

export { Emitter, IFRAME_API_URL, MIN_PLAYER_SIZE, MusicController, Queue, YT_STATE, YouTubePlayer, YouTubePlayerError, loadIframeApi, resetIframeApiLoader, toPlayerError, toPlayerState };
