const React = require('react');
const { createElement: h, useEffect, useRef, useState } = React;
const viewId = 'visualizer';
const styleId = 'nuclear-projectm-sidebar';
const endpointId = 'localEndpoint';

function validEndpoint(value) {
  const match = typeof value === 'string'
    && /^http:\/\/127\.0\.0\.1:([1-9]\d{0,4})\/view\/[a-f0-9]{48}$/.exec(value.trim());
  return match && Number(match[1]) <= 65535 ? match[0] : '';
}
const css = `
[data-testid="sidebar-navigation"] a[href="/dashboard"] { order: -2; }
[data-testid="sidebar-navigation"] [data-testid="custom-view-sidebar-entries"]
  a[href="/plugin/nuclear-projectm/visualizer"] { order: -1; }
.pm-view { position:relative; width:100%; height:100%; display:grid; place-items:center;
  overflow:hidden; background:#090c10; color:#b7c1d0; }
.pm-view:fullscreen { width:100vw; height:100vh; }
.pm-view > img { position:absolute; inset:0; width:100%; height:100%; object-fit:contain; }
.pm-view > .pm-cover { padding:clamp(8px,4vw,48px); box-sizing:border-box; }
.pm-view > p { margin:1rem; text-align:center; }
.pm-menu { position:absolute; z-index:2; width:min(360px,calc(100% - 16px));
  max-height:calc(100% - 16px); overflow:auto; box-sizing:border-box; display:grid;
  gap:10px; padding:14px; color:#f0f3f8; background:#171d26;
  border:1px solid #485568; border-radius:12px; box-shadow:0 12px 40px #000b; font-size:14px; }
.pm-menu h2 { font-size:15px; margin:0; }
.pm-menu p { margin:0; }
.pm-menu section { display:grid; gap:5px; border-top:1px solid #394557; padding-top:8px; }
.pm-menu button,.pm-menu input,.pm-menu select { font:inherit; color:inherit;
  background:#232d3a; border:1px solid #4a5870; border-radius:5px; padding:5px 8px; }
.pm-menu button { text-align:left; cursor:pointer; }
.pm-menu button:disabled { opacity:.55; cursor:default; }
.pm-menu button:hover:not(:disabled), .pm-menu button[aria-pressed="true"] { background:#354a66; }
.pm-menu label { display:grid; grid-template-columns:1fr minmax(0,55%); gap:8px; align-items:center; }
.pm-menu select { appearance:none; color:#f0f3f8 !important; background-color:#232d3a !important;
  padding-right:22px; background-repeat:no-repeat; background-size:5px 5px;
  background-position:calc(100% - 13px) 50%,calc(100% - 8px) 50%;
  background-image:linear-gradient(45deg,transparent 50%,#b7c1d0 50%),
                   linear-gradient(135deg,#b7c1d0 50%,transparent 50%); }
.pm-menu select option { color:#f0f3f8; background:#232d3a; }
.pm-menu .pm-list { max-height:135px; overflow:auto; display:grid; gap:3px; }
.pm-menu .pm-row { display:flex; flex-wrap:wrap; gap:6px; align-items:center; }
.pm-menu .pm-note { font-size:12px; color:#b7c1d0; overflow-wrap:anywhere; }
.pm-menu .pm-error { color:#ffb4a9; }
`;

function artworkOf(item) {
  const track = item?.track;
  const images = [...(track?.artwork?.items || []), ...(track?.album?.artwork?.items || [])];
  const valid = images.filter((entry) => typeof entry.url === 'string' && /^https?:\/\//i.test(entry.url));
  return valid.find((entry) => entry.purpose === 'cover')?.url || valid[0]?.url;
}

async function requestSettings(api, endpoint, action) {
  const settingsUrl = endpoint.replace('/view/', '/settings/');
  const response = await api.Http.fetch(settingsUrl, action ? {
    method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(action),
  } : undefined);
  const result = await response.json();
  if (!response.ok) throw new Error(result.error || 'No se pudieron aplicar los ajustes.');
  return result;
}

function Choice({ label, value, options, onChange }) {
  return h('label', null, label, h('select', {
    value, onChange: (event) => onChange(event.target.value),
  }, options.map(([key, text]) => h('option', { key, value: key }, text))));
}

function Visualizer({ api }) {
  const [endpoint, setEndpoint] = useState('');
  const [playing, setPlaying] = useState(false);
  const [attempt, setAttempt] = useState(0);
  const [failed, setFailed] = useState(false);
  const [artFailed, setArtFailed] = useState(false);
  const [item, setItem] = useState(null);
  const [settings, setSettings] = useState(null);
  const [menu, setMenu] = useState(null);
  const [query, setQuery] = useState('');
  const [error, setError] = useState('');
  const [busy, setBusy] = useState(false);
  const image = useRef(null);
  const stage = useRef(null);
  const panel = useRef(null);
  const art = artworkOf(item);
  const mode = settings?.mode || 'projectm';

  useEffect(() => {
    let current = true;
    const setPlayback = (state) => {
      if (current) setPlaying(state.status === 'playing');
    };
    const setTrack = (track) => {
      if (current) setItem(track);
    };
    const unsubscribe = api.Playback.subscribe(setPlayback);
    const unsubscribeQueue = api.Queue.subscribeToCurrentItem(setTrack);
    api.Playback.getState().then(setPlayback).catch(() => {});
    api.Queue.getCurrentItem().then(setTrack).catch(() => {});
    return () => {
      current = false;
      unsubscribe();
      unsubscribeQueue();
    };
  }, [api]);

  useEffect(() => {
    let current = true;
    const updateEndpoint = (value) => {
      if (current) setEndpoint(validEndpoint(value));
    };
    const unsubscribe = api.Settings.subscribe(endpointId, updateEndpoint);
    api.Settings.get(endpointId).then(updateEndpoint).catch(() => {});
    return () => {
      current = false;
      unsubscribe();
    };
  }, [api]);

  useEffect(() => {
    setSettings(null);
    setError('');
    if (!endpoint) return;
    let current = true;
    requestSettings(api, endpoint).then((value) => { if (current) setSettings(value); }).catch(() => {});
    return () => { current = false; };
  }, [api, endpoint]);

  useEffect(() => { setArtFailed(false); }, [art]);
  const streaming = Boolean(endpoint) && playing && mode === 'projectm';

  useEffect(() => {
    if (!streaming) setFailed(false);
  }, [streaming]);

  useEffect(() => {
    if (!streaming || !failed) return;
    const retry = setTimeout(() => {
      setFailed(false);
      setAttempt((value) => value + 1);
    }, 1400);
    return () => clearTimeout(retry);
  }, [streaming, failed]);

  useEffect(() => {
    const element = image.current;
    return () => { if (element) element.removeAttribute('src'); };
  }, [endpoint, streaming, attempt]);

  useEffect(() => {
    if (!menu) return;
    panel.current?.focus();
    function closeOutside(event) {
      if (!panel.current?.contains(event.target)) setMenu(null);
    }
    function closeOnEscape(event) {
      if (event.key === 'Escape') setMenu(null);
    }
    document.addEventListener('pointerdown', closeOutside);
    document.addEventListener('keydown', closeOnEscape);
    return () => {
      document.removeEventListener('pointerdown', closeOutside);
      document.removeEventListener('keydown', closeOnEscape);
    };
  }, [menu]);

  useEffect(() => {
    if (!menu || busy || !endpoint) return;
    let active = true;
    const timer = setInterval(() => {
      requestSettings(api, endpoint).then((value) => { if (active) setSettings(value); }).catch(() => {});
    }, 2300);
    return () => { active = false; clearInterval(timer); };
  }, [api, endpoint, menu, busy]);

  async function apply(action) {
    setBusy(true);
    setError('');
    try {
      setSettings(await requestSettings(api, endpoint, action));
    } catch (problem) {
      setError(problem.message || 'No se pudo conectar al servicio de projectM.');
    } finally {
      setBusy(false);
    }
  }

  async function openMenu(x, y) {
    setQuery('');
    setError('');
    setMenu({ x, y });
    if (!endpoint) return;
    try {
      setSettings(await requestSettings(api, endpoint));
    } catch {
      setError('No se pudo conectar al servicio de projectM.');
    }
  }

  async function fullscreen() {
    setMenu(null);
    try {
      if (document.fullscreenElement === stage.current) await document.exitFullscreen();
      else await stage.current.requestFullscreen();
    } catch {
      setError('La ventana de Nuclear no aceptó la pantalla completa.');
    }
  }

  const message = !endpoint ? 'Pega la dirección del motor local en las preferencias de Plugins.'
    : mode === 'cover' ? 'Esta pista no tiene una carátula disponible.'
    : !playing ? 'Reproduce algo en Nuclear para iniciar projectM.'
    : failed ? 'Reconectando el visualizador…' : 'Iniciando projectM…';
  let listed = [];
  if (settings) {
    const search = query.trim().toLocaleLowerCase();
    listed = settings.presets.filter((value) => !search || value.toLocaleLowerCase().includes(search));
  }
  const action = (label, run, props = {}) => h('button', { type: 'button', onClick: run, ...props }, label);
  const currentName = settings?.current || settings?.preset;
  const caption = currentName?.replace(/\.(milk|prjm)$/i, '');

  return h('section', {
    className: 'pm-view', ref: stage, tabIndex: 0,
    'aria-label': 'Visualizador projectM',
    onContextMenu: (event) => {
      event.preventDefault();
      const bounds = stage.current.getBoundingClientRect();
      void openMenu(event.clientX - bounds.left, event.clientY - bounds.top);
    },
    onDoubleClick: () => { void fullscreen(); },
    onKeyDown: (event) => {
      if (panel.current?.contains(event.target)) return;
      if (event.key === 'ContextMenu' || (event.shiftKey && event.key === 'F10')) {
        event.preventDefault();
        void openMenu(16, 16);
      } else if (event.key.toLowerCase() === 'f') {
        event.preventDefault();
        void fullscreen();
      }
    },
  },
  h('p', { role: 'status' }, error && !menu ? error : message),
  streaming && h('img', {
    key: `${endpoint}:${attempt}`, ref: image, src: `${endpoint}?attempt=${attempt}`, alt: '',
    draggable: false, onError: () => setFailed(true), onLoad: () => setFailed(false),
    style: { visibility: failed ? 'hidden' : 'visible' },
  }),
  mode === 'cover' && art && !artFailed && h('img', {
    className: 'pm-cover', src: art, alt: item?.track?.album?.title || 'Carátula',
    draggable: false, onError: () => setArtFailed(true),
  }),
  menu && h('div', {
    className: 'pm-menu', ref: panel, role: 'dialog', tabIndex: -1, 'aria-label': 'Opciones del visualizador',
    onDoubleClick: (event) => event.stopPropagation(),
    style: {
      left: `clamp(8px, ${menu.x}px, max(8px, calc(100% - 368px)))`,
      top: `clamp(8px, ${menu.y}px, max(8px, calc(100% - 430px)))`,
    },
  },
  h('h2', null, 'Visualizador'),
  error && h('p', { role: 'alert', className: 'pm-error' }, error),
  h('div', { className: 'pm-row' },
    action(mode === 'projectm' ? '● projectM' : '○ projectM', () => apply({ mode: 'projectm' }),
      { 'aria-pressed': mode === 'projectm', disabled: busy || !endpoint }),
    action(mode === 'cover' ? '● Solo carátula' : '○ Solo carátula', () => apply({ mode: 'cover' }),
      { 'aria-pressed': mode === 'cover', disabled: busy || !endpoint }),
    action(document.fullscreenElement ? 'Salir de pantalla completa' : 'Pantalla completa', fullscreen)),
  settings && mode === 'projectm' && h(React.Fragment, null,
    h('section', null,
      h('p', { className: 'pm-note' }, caption ? `Actual · ${caption}` : 'Sin preset activo'),
      h('div', { className: 'pm-row' },
        action('Siguiente preset', () => apply({ next: true }), { disabled: busy }),
        action(settings.locked ? 'Desfijar preset' : 'Fijar preset actual',
          () => apply({ locked: !settings.locked }),
          { 'aria-pressed': settings.locked, disabled: busy || (!settings.locked && !currentName) })),
      h(Choice, { label: 'Colección', value: settings.collection,
        options: settings.collections.map(({ id, label, count }) => [id, `${label} (${count})`]),
        onChange: (collection) => { setQuery(''); void apply({ collection, locked: false }); } }),
      h('input', { value: query, type: 'search', 'aria-label': 'Buscar presets',
        placeholder: 'Buscar presets', onChange: (event) => setQuery(event.target.value) }),
      h('div', { className: 'pm-list', 'aria-label': 'Presets' },
        listed.slice(0, 60).map((preset) => action(
          `${preset === currentName ? '● ' : ''}${preset.replace(/\.(milk|prjm)$/i, '')}`,
          () => apply({ preset }), { key: preset, title: preset, disabled: busy, 'aria-pressed': preset === currentName },
        ))),
      listed.length > 60 && h('p', { className: 'pm-note' }, `Primeros 60 de ${listed.length}. Filtra por nombre.`)),
    h('section', null,
      h(Choice, { label: 'Duración', value: settings.duration,
        options: [...new Set([15, 25, 38, 60, 90, settings.duration])].sort((a,b) => a-b).map((value) => [value, `${value} s`]),
        onChange: (duration) => apply({ duration: Number(duration) }) }),
      h(Choice, { label: 'Transición', value: settings.transition,
        options: [...new Set([0, 2, 4, 8, 12, settings.transition])].sort((a,b) => a-b).map((value) => [value, `${value} s`]),
        onChange: (transition) => apply({ transition: Number(transition) }) }),
      h(Choice, { label: 'Calidad', value: settings.quality,
        options: [['baja', 'Baja'], ['media', 'Media'], ['alta', 'Alta']],
        onChange: (quality) => apply({ quality }) })))));
}

module.exports = {
  async onEnable(api) {
    await api.Settings.register([{
      id: endpointId,
      title: 'projectM · Dirección del motor local',
      description: 'Pega la dirección que imprime motor/setup --address. Es privada para tu instalación.',
      category: 'plugins',
      kind: 'string',
      default: '',
      widget: { type: 'text', placeholder: 'http://127.0.0.1:…' },
    }]);
    api.Views.register({
      id: viewId, title: 'Visualizador', icon: 'AudioLines',
      routes: [{ path: '/', component: Visualizer }],
    });
    document.getElementById(styleId)?.remove();
    const style = document.createElement('style');
    style.id = styleId;
    style.textContent = css;
    document.head.append(style);
  },
  onDisable(api) {
    api.Views.unregister(viewId);
    document.getElementById(styleId)?.remove();
  },
};
