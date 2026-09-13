// The playback side of som for Windows. The app owns the queue and the catalog; it tells this page
// which YouTube video to play and the page drives the official IFrame player through jume's
// @vufh/youtube-player, reporting state back. The player stays visible in the app's sidebar tile.
import { YouTubePlayer } from './youtube-player.js';

const webview = window.chrome?.webview;
const send = message => webview?.postMessage(message);

// The page has no visible console: forward failures and warnings to the app's player.log.
window.addEventListener('error', event => send({ ev: 'log', level: 'error', message: `${event.message} (${event.filename}:${event.lineno})` }));
window.addEventListener('unhandledrejection', event => send({ ev: 'log', level: 'error', message: String(event.reason?.message ?? event.reason) }));
for (const level of ['warn', 'error']) {
  const original = console[level].bind(console);
  console[level] = (...args) => { original(...args); send({ ev: 'log', level, message: args.map(String).join(' ') }); };
}

let player = null;
let volume = 0.8;
let muted = false;

function reportFailure(error) {
  send({ ev: 'error', code: error?.code ?? 'load_failed', message: String(error?.message ?? error) });
}

// The IFrame player is created with the first song, so an empty tile shows the idle card instead.
function ensurePlayer() {
  if (player) return player;
  document.getElementById('idle').hidden = true;
  // Pass the element itself: a string here is handed to YT.Player as an element id, not a selector.
  player = new YouTubePlayer({ element: document.getElementById('player'), width: '100%', height: '100%', volume, playerVars: { playsinline: 1, rel: 0 } });
  player.on('statechange', state => send({ ev: 'state', state }));
  player.on('timeupdate', ({ currentTime, duration }) => send({ ev: 'time', t: currentTime, d: duration }));
  player.on('volumechange', ({ volume: v, muted: m }) => send({ ev: 'volume', volume: v, muted: m }));
  player.on('error', error => send({ ev: 'error', code: error.code, message: error.message }));
  // The IFrame player reports its own default volume on ready; restore the app's after it.
  player.ready().then(() => { player.setVolume(volume); if (muted) player.mute(); }).catch(reportFailure);
  return player;
}

const commands = {
  init: ({ volume: v = 0.8, muted: m = false }) => { volume = v; muted = m; },
  load: ({ videoId, autoplay = false }) => ensurePlayer().load(videoId, { autoplay }).catch(reportFailure),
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
