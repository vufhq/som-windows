// The playback side of som for Windows. The native app sends commands; this page drives the
// official YouTube IFrame player through jume's @vufh/youtube-player (MusicController + Queue)
// and reports state back. The player stays visible in the app's Now Playing panel.
import { MusicController, Queue, YouTubePlayer } from './youtube-player.js';

const webview = window.chrome?.webview;
const send = message => webview?.postMessage(message);

// The page has no visible console: forward failures and warnings to the app's player.log.
window.addEventListener('error', event => send({ ev: 'log', level: 'error', message: `${event.message} (${event.filename}:${event.lineno})` }));
window.addEventListener('unhandledrejection', event => send({ ev: 'log', level: 'error', message: String(event.reason?.message ?? event.reason) }));
for (const level of ['warn', 'error']) {
  const original = console[level].bind(console);
  console[level] = (...args) => { original(...args); send({ ev: 'log', level, message: args.map(String).join(' ') }); };
}

let music = null;
let tracks = [];

function publishQueue(state) {
  send({
    ev: 'queue',
    current: state.current?.id ?? '',
    upcoming: state.upcoming.map(track => track.id).join(','),
    shuffle: state.shuffle,
    repeat: state.repeat,
  });
}

function reportFailure(error) {
  send({ ev: 'error', code: error?.code ?? 'load_failed', message: String(error?.message ?? error) });
}

function init({ tracks: list = [], index = 0, volume = 0.8 }) {
  if (music) return;
  tracks = list;
  // Pass the element itself: a string here is handed to YT.Player as an element id, not a selector.
  const player = new YouTubePlayer({ element: document.getElementById('player'), width: '100%', height: '100%', volume, playerVars: { playsinline: 1, rel: 0 } });
  const queue = new Queue({ tracks });
  music = new MusicController({ player, queue });

  music.on('statechange', state => send({ ev: 'state', state }));
  music.on('timeupdate', ({ currentTime, duration }) => send({ ev: 'time', t: currentTime, d: duration }));
  music.on('trackchange', ({ track }) => send({ ev: 'track', id: track.id }));
  music.on('queuechange', publishQueue);
  music.on('volumechange', ({ volume, muted }) => send({ ev: 'volume', volume, muted }));
  music.on('error', error => send({ ev: 'error', code: error.code, message: error.message }));
  music.on('queueend', () => send({ ev: 'queueend' }));

  // The IFrame player reports its own default volume on ready; restore the saved one after it.
  player.ready().then(() => player.setVolume(volume)).catch(() => {});

  const start = tracks[index] ?? tracks[0];
  if (start) {
    queue.jumpTo(start.id);
    send({ ev: 'track', id: start.id });
    player.load(start.id).catch(reportFailure);
  }
  publishQueue(queue.state);
}

const commands = {
  init,
  play: ({ index }) => { const track = tracks[index]; if (track) music.play(track).catch(reportFailure); },
  pause: () => music.pause(),
  resume: () => {
    if (music.player.getState() === 'ended') music.seek(0);
    music.play().catch(reportFailure);
  },
  next: () => music.next().catch(reportFailure),
  previous: () => music.previous().catch(reportFailure),
  seek: ({ t }) => music.seek(t),
  volume: ({ v }) => music.setVolume(v),
  mute: ({ on }) => (on ? music.mute() : music.unmute()),
  shuffle: ({ on }) => music.setShuffle(on),
  repeat: ({ mode }) => music.setRepeat(mode),
};

webview?.addEventListener('message', ({ data }) => {
  const command = commands[data?.cmd];
  if (!command || (data.cmd !== 'init' && !music)) return;
  try {
    command(data);
  } catch (error) {
    reportFailure(error);
  }
});

send({ ev: 'ready' });
