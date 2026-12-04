/* ---------- the palette: real commands, word-prefix search, and the window answers ---------- */
(() => {
  const q = document.getElementById('q'), rows = document.getElementById('rows'), count = document.getElementById('count');
  const osd = document.getElementById('osd'), subline = document.getElementById('subline'), vol = document.getElementById('vol'), play = document.getElementById('play');
  const norm = s => s.toLowerCase().replace(/ё/g, 'е');
  const words = s => norm(s).split(/[^a-zа-я0-9+]+/).filter(Boolean);
  ACTIONS.forEach(a => { a.w = words(a.name + ' ' + a.group + ' ' + (a.kw || '')); a.nw = words(a.name); });
  const score = (a, toks) => {
    let total = 0;
    for (const t of toks) {
      if (a.nw.some(w => w.startsWith(t))) total += 3;
      else if (a.w.some(w => w.startsWith(t))) total += 2;
      else if (norm(a.name).includes(t)) total += 1;
      else return 0;
    }
    return total;
  };
  const grams = s => { const g = new Set(); s = ' ' + norm(s) + ' '; for (let i = 0; i < s.length - 2; i++) g.add(s.slice(i, i + 3)); return g; };
  const near = v => { const qg = grams(v); return ACTIONS.map(a => { const ag = grams(a.name + ' ' + (a.kw || '')); let n = 0; qg.forEach(x => ag.has(x) && n++); return [n / (qg.size || 1), a]; })
    .sort((x, y) => y[0] - x[0]).slice(0, 3).map(x => x[1]); };

  let list = [], sel = 0, typing = !matchMedia('(prefers-reduced-motion: reduce)').matches, timer, fuzzy = false;
  const row = (a, i) => `<div class="row${i === sel ? ' on' : ''}" role="option" aria-selected="${i === sel}" data-i="${i}"><span>${a.name}</span>${a.key ? `<span class="k">${a.key}</span>` : ''}</div>`;
  const render = () => {
    const v = norm(q.value.trim()), toks = v.split(/\s+/).filter(Boolean);
    fuzzy = false;
    list = !toks.length ? ACTIONS.slice() : ACTIONS.map(a => [score(a, toks), a]).filter(x => x[0]).sort((x, y) => y[0] - x[0]).map(x => x[1]);
    if (toks.length && !list.length) { list = near(v); fuzzy = true; }
    sel = Math.min(sel, Math.max(0, list.length - 1));
    count.textContent = fuzzy ? 'похожие' : list.length + ' из ' + ACTIONS.length;
    let html = fuzzy ? '<div class="empty">Точно такой команды нет. Похожие:</div>' : '', g = '';
    list.forEach((a, i) => {
      if (!fuzzy && !toks.length && a.group !== g) { g = a.group; html += `<div class="grp">${g}</div>`; }
      html += row(a, i);
    });
    rows.innerHTML = html;
    const on = rows.querySelector('.row.on'); if (on && !typing) { const t = on.offsetTop, bt = t + on.offsetHeight; if (t < rows.scrollTop) rows.scrollTop = t - 6; else if (bt > rows.scrollTop + rows.clientHeight) rows.scrollTop = bt - rows.clientHeight + 6; } /* only the list scrolls, never the page */
  };

  // what the window shows when a command runs: the player's own on-screen message
  let v = 70, subSize = 24, speed = 1, paused = false, osdT;
  const say = t => { osd.textContent = t; osd.classList.add('on'); clearTimeout(osdT); osdT = setTimeout(() => osd.classList.remove('on'), 1200); };
  const flashVol = () => { const b = vol.parentElement; b.classList.add('flash'); setTimeout(() => b.classList.remove('flash'), 600); };
  const fmt = x => String(x).replace('.', ',');
  const act = a => {
    switch (a.id) {
      case 'audio.volume_up': v = Math.min(100, v + 5); vol.style.width = v + '%'; flashVol(); return say('Громкость ' + v + ' %');
      case 'audio.volume_down': v = Math.max(0, v - 5); vol.style.width = v + '%'; flashVol(); return say('Громкость ' + v + ' %');
      case 'audio.mute': vol.style.width = vol.style.width === '0%' ? v + '%' : '0%'; return say(vol.style.width === '0%' ? 'Без звука' : 'Громкость ' + v + ' %');
      case 'subtitles.toggle': subline.hidden = !subline.hidden; return say(subline.hidden ? 'Субтитры скрыты' : 'Субтитры: русские');
      case 'subtitles.cycle': subline.hidden = false; return say('Субтитры: русские (2 из 3)');
      case 'subtitles.bigger': subSize = Math.min(34, subSize + 2); subline.style.fontSize = subSize + 'px'; subline.hidden = false; return say('Размер субтитров ' + Math.round(subSize / 24 * 100) + ' %');
      case 'subtitles.smaller': subSize = Math.max(16, subSize - 2); subline.style.fontSize = subSize + 'px'; subline.hidden = false; return say('Размер субтитров ' + Math.round(subSize / 24 * 100) + ' %');
      case 'playback.speed_up': speed = Math.min(4, +(speed + .25).toFixed(2)); return say('Скорость ' + fmt(speed) + '×');
      case 'playback.speed_down': speed = Math.max(.25, +(speed - .25).toFixed(2)); return say('Скорость ' + fmt(speed) + '×');
      case 'playback.speed_reset': speed = 1; return say('Скорость 1×');
      case 'playback.play_pause':
        paused = !paused;
        play.innerHTML = paused ? '<svg class="ico" viewBox="0 0 24 24" style="fill:currentColor"><path d="M8 5.5v13l10-6.5z"/></svg>' : '<svg class="ico" viewBox="0 0 24 24" style="fill:currentColor"><path d="M7.5 5.5h3v13h-3zM13.5 5.5h3v13h-3z"/></svg>';
        return say(paused ? 'Пауза' : 'Играет');
      default: return say(a.name);
    }
  };
  const run = i => { const a = list[i]; if (!a) return; const el = rows.querySelector(`[data-i="${i}"]`); if (el) { el.classList.add('done'); setTimeout(() => el.classList.remove('done'), 360); } act(a); };

  q.addEventListener('input', () => { sel = 0; osd.classList.remove('on'); render(); });
  q.addEventListener('keydown', e => {
    if (e.key === 'ArrowDown') { sel = Math.min(sel + 1, list.length - 1); render(); e.preventDefault(); }
    if (e.key === 'ArrowUp') { sel = Math.max(sel - 1, 0); render(); e.preventDefault(); }
    if (e.key === 'Enter') run(sel);
    if (e.key === 'Escape') { q.value = ''; sel = 0; render(); }
  });
  rows.addEventListener('click', e => { const r = e.target.closest('.row'); if (!r) return; sel = +r.dataset.i; render(); run(sel); });
  const stop = () => { if (!typing) return; typing = false; clearTimeout(timer); q.value = ''; sel = 0; render(); };
  ['pointerdown', 'focus', 'keydown'].forEach(ev => q.addEventListener(ev, stop, { once: true }));
  rows.addEventListener('pointerdown', () => { typing = false; clearTimeout(timer); }, { once: true });
  if (innerWidth < 760) q.placeholder = 'Найти команду';
  render();

  // until the visitor types, the box types for them and runs what it found
  const demo = [['громк', 0], ['субтитры', 2], ['скорость', 0], ['торрент', 0], ['колорист', 0]];
  let w = 0, c = 0, back = false;
  const tick = () => {
    if (!typing) return;
    const [word, pick] = demo[w];
    if (!back) {
      c++;
      if (c >= word.length) { q.value = word; sel = pick; render(); back = true; timer = setTimeout(() => { if (typing) run(sel); timer = setTimeout(tick, 1300); }, 700); return; }
    } else { c--; if (c <= 0) { back = false; w = (w + 1) % demo.length; } }
    q.value = word.slice(0, c); sel = 0; render();
    timer = setTimeout(tick, back ? 40 : 105);
  };
  if (typing) new IntersectionObserver((e, o) => { if (e[0].isIntersecting) { timer = setTimeout(tick, 500); o.disconnect(); } }, { threshold: .4 }).observe(rows);

  // the Scoop line copies itself
  document.querySelectorAll('[data-copy]').forEach(b => b.addEventListener('click', async () => {
    const label = b.firstChild.nodeValue;
    try { await navigator.clipboard.writeText(b.dataset.copy); b.firstChild.nodeValue = 'Скопировано'; }
    catch { b.firstChild.nodeValue = b.dataset.copy; }
    setTimeout(() => { b.firstChild.nodeValue = label; }, 1400);
  }));
})();
