/* Shared by every page: the nav (the player's pages in a panel, the phone menu) and the copy buttons.
   The parts of single pages follow; each starts only when its element is on the page. */
(() => {
  const nav = document.querySelector('.nav'); if (!nav) return;
  const btn = nav.querySelector('.links > button'), mega = document.getElementById('mega'), menu = nav.querySelector('.menu-btn');
  const set = open => { mega.classList.toggle('open', open); btn.setAttribute('aria-expanded', open); };
  btn.addEventListener('click', e => { e.stopPropagation(); set(!mega.classList.contains('open')); });
  document.addEventListener('click', e => { if (!nav.contains(e.target)) set(false); });
  document.addEventListener('keydown', e => {
    if (e.key !== 'Escape') return;
    if (mega.classList.contains('open')) { set(false); btn.focus(); }
    if (nav.classList.contains('menu-open')) { nav.classList.remove('menu-open'); menu.setAttribute('aria-expanded', false); menu.focus(); }
  });
  menu.addEventListener('click', () => {
    const open = nav.classList.toggle('menu-open'); menu.setAttribute('aria-expanded', open);
    document.body.style.overflow = open ? 'hidden' : '';
  });
})();

const ru = document.documentElement.lang === 'ru';
const reduceMotion = matchMedia('(prefers-reduced-motion: reduce)').matches;

/* runs fn once when el comes into view */
const onView = (el, fn, threshold = .45) => new IntersectionObserver((e, o) => { if (e[0].isIntersecting) { o.disconnect(); fn(); } }, { threshold }).observe(el);

/* video, on a click: the file, the clock to 0.42 s, the frame fading in from black over the last 200 ms.
   At rest the frame and 0.42 stand, so nothing changes because the page scrolled. */
document.querySelectorAll('[data-demo="first-frame"]').forEach(sec => {
  const stage = sec.querySelector('.stage'), n = sec.querySelector('.n'), again = sec.querySelector('button');
  const fmt = t => (ru ? t.toFixed(2).replace('.', ',') : t.toFixed(2));
  again.addEventListener('click', () => {
    if (reduceMotion) return;
    stage.classList.remove('run'); void stage.offsetWidth; stage.classList.add('run');
    const t0 = performance.now();
    const tick = now => { const t = Math.min(.42, (now - t0) / 1000); n.textContent = fmt(t); if (t < .42) requestAnimationFrame(tick); };
    requestAnimationFrame(tick);
  });
});

/* subtitles: the five presets on one frame */
document.querySelectorAll('[data-demo="substyles"]').forEach(sec => {
  const stage = sec.querySelector('.stage'), btns = [...sec.querySelectorAll('.seg button')];
  btns.forEach(b => b.addEventListener('click', () => { stage.dataset.style = b.dataset.s; btns.forEach(x => x.setAttribute('aria-pressed', x === b)); }));
});

/* torrents, on a click: the player's own messages while a torrent starts (its real strings, made-up numbers) */
document.querySelectorAll('[data-demo="buffer"]').forEach(sec => {
  const msg = sec.querySelector('.osd'), bar = sec.querySelector('.buf i'), btn = sec.querySelector('button');
  const steps = JSON.parse(sec.dataset.steps);
  let timer;
  btn.addEventListener('click', () => {
    clearTimeout(timer);
    let i = 0;
    const next = () => { const [text, p] = steps[i]; msg.textContent = text; bar.style.width = p + '%'; if (++i < steps.length) timer = setTimeout(next, reduceMotion ? 0 : 900); };
    next();
  });
});

/* control: the command list filters as you type; on a phone the groups start closed */
(() => {
  const q = document.getElementById('cmd-q'), list = document.getElementById('cmds'), count = document.getElementById('cmd-count');
  if (!q || !list) return;
  const groups = [...list.querySelectorAll('details')], all = list.querySelectorAll('li').length;
  if (innerWidth < 760) groups.forEach(d => d.removeAttribute('open'));
  const run = () => {
    const toks = q.value.toLowerCase().replace(/ё/g, 'е').split(/\s+/).filter(Boolean);
    let n = 0;
    groups.forEach(d => {
      let shown = 0;
      d.querySelectorAll('li').forEach(li => { const ok = toks.every(t => li.dataset.k.replace(/ё/g, 'е').includes(t)); li.hidden = !ok; if (ok) shown++; });
      d.hidden = !shown; if (toks.length && shown) d.open = true; n += shown;
    });
    count.textContent = toks.length ? `${n} / ${all}` : String(all);
  };
  q.addEventListener('input', run); run();
})();

document.querySelectorAll('[data-copy]').forEach(b => b.addEventListener('click', async () => {
  const label = b.firstChild.nodeValue;
  try { await navigator.clipboard.writeText(b.dataset.copy); b.firstChild.nodeValue = ru ? 'Скопировано' : 'Copied'; }
  catch { b.firstChild.nodeValue = b.dataset.copy; }
  setTimeout(() => { b.firstChild.nodeValue = label; }, 1400);
}));
