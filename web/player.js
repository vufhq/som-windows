// The playback side of som for Windows. The app owns the queue and the catalog; it tells this page
// which YouTube video to play and the page drives the official IFrame player through jume's
// @vufh/youtube-player, reporting state back. The player stays visible in the app's sidebar tile.
import { YouTubePlayer } from './youtube-player.js';

const webview = window.chrome?.webview;
const send = message => webview?.postMessage(message);

// The page has no visible console: forward failures and warnings to the app's player.log.
window.addEventListener('error', event => {
  send({ ev: 'log', level: 'error', message: `${event.message} (${event.filename}:${event.lineno})` });
  // Seen in the app: the IFrame player's API methods vanish (the embed lost its connection to this
  // page), and every read of the player then throws. Rebuild it rather than stay stuck.
  if (/is not a function/.test(event.message) && /youtube-player\.js/.test(event.filename ?? '')) rebuild(event.message);
});
window.addEventListener('unhandledrejection', event => send({ ev: 'log', level: 'error', message: String(event.reason?.message ?? event.reason) }));
for (const level of ['warn', 'error']) {
  const original = console[level].bind(console);
  console[level] = (...args) => { original(...args); send({ ev: 'log', level, message: args.map(String).join(' ') }); };
}

// som's transport bar is the control surface, so the player's own control bar is switched off with
// the IFrame API's documented parameters. YouTube's logo, link and title overlay stay: they are
// required branding (jume docs/compliance.md), and so is a visible player of at least 200x200.
const PLAYER_VARS = {
  controls: 0,       // no control bar
  disablekb: 1,      // YouTube's keyboard shortcuts would fight som's
  fs: 0,             // no fullscreen button
  iv_load_policy: 3, // no annotations
  rel: 0,            // end-of-video suggestions from the same channel only
  playsinline: 1,
};

let player = null;
let volume = 0.8;
let muted = false;
// What is playing, so a rebuilt player can pick up where the old one stopped.
let current = { videoId: null, time: 0, playing: false };
let rebuilding = false;

function reportFailure(error) {
  send({ ev: 'error', code: error?.code ?? 'load_failed', message: String(error?.message ?? error) });
}

function createPlayer() {
  document.getElementById('idle').hidden = true;
  let element = document.getElementById('player');
  if (!element) {
    element = document.createElement('div');
    element.id = 'player';
    document.body.appendChild(element);
  }
  // Pass the element itself: a string here is handed to YT.Player as an element id, not a selector.
  const p = new YouTubePlayer({ element, width: '100%', height: '100%', volume, playerVars: PLAYER_VARS });
  p.on('statechange', state => {
    current.playing = state === 'playing' || state === 'buffering';
    send({ ev: 'state', state });
  });
  p.on('timeupdate', ({ currentTime, duration }) => {
    current.time = currentTime;
    send({ ev: 'time', t: currentTime, d: duration });
  });
  p.on('volumechange', ({ volume: v, muted: m }) => send({ ev: 'volume', volume: v, muted: m }));
  p.on('error', error => send({ ev: 'error', code: error.code, message: error.message }));
  // The IFrame player reports its own default volume on ready; restore the app's after it.
  p.ready().then(() => { p.setVolume(volume); if (muted) p.mute(); }).catch(reportFailure);
  return p;
}

// The IFrame player is created with the first song, so an empty tile shows the idle card instead.
function ensurePlayer() {
  player ??= createPlayer();
  return player;
}

function rebuild(reason) {
  if (rebuilding || !player) return;
  rebuilding = true;
  const embed = document.getElementById('player');
  send({ ev: 'log', level: 'warn', message: `rebuilding the YouTube player (${reason}); embed was ${embed?.src?.slice(0, 140) ?? 'missing'}` });
  const { videoId, time, playing } = current;
  try { player.destroy(); } catch { /* already broken */ }
  player = createPlayer();
  if (videoId) player.load(videoId, { autoplay: playing, startSeconds: Math.max(0, time - 1) }).catch(reportFailure);
  // One rebuild at a time; a player that breaks again right away is left to report its errors.
  setTimeout(() => { rebuilding = false; }, 5000);
}

const commands = {
  init: ({ volume: v = 0.8, muted: m = false }) => { volume = v; muted = m; },
  load: ({ videoId, autoplay = false }) => {
    current = { videoId, time: 0, playing: autoplay };
    ensurePlayer().load(videoId, { autoplay }).catch(reportFailure);
  },
  play: () => player?.play(),
  pause: () => player?.pause(),
  seek: ({ t }) => player?.seek(t),
  volume: ({ v }) => { volume = v; player?.setVolume(v); },
  mute: ({ on }) => { muted = on; if (on) player?.mute(); else player?.unmute(); },
};

webview?.addEventListener('message', ({ data }) => {
  const command = commands[data?.cmd];
  if (!command) return;
  try {
    command(data);
  } catch (error) {
    reportFailure(error);
  }
});

send({ ev: 'ready' });
