/* a phone gets sharp 4:5 crops made for it; everything else the whole window */
const IMG = k => (innerWidth < 760 && IMAGES[k + '_m']) || IMAGES[k];

/* ---------- shared GL helpers: one program per canvas, drawn from the one clock ---------- */
const GL = (() => {
  const VS = 'attribute vec2 p;varying vec2 v;void main(){v=p*.5+.5;gl_Position=vec4(p,0.,1.);}';
  const COMMON = `precision highp float;
  float h(vec2 p){p=fract(p*vec2(123.34,456.21));p+=dot(p,p+45.32);return fract(p.x*p.y);}
  float n(vec2 p){vec2 i=floor(p),f=fract(p);f=f*f*(3.-2.*f);return mix(mix(h(i),h(i+vec2(1,0)),f.x),mix(h(i+vec2(0,1)),h(i+vec2(1,1)),f.x),f.y);}
  float fbm(vec2 p){float v=0.,a=.5;for(int i=0;i<4;i++){v+=a*n(p);p*=2.03;a*=.5;}return v;}
  vec3 spec(float x){vec3 c=mix(vec3(.55,.72,1.),vec3(.62,.95,.82),smoothstep(.0,.45,x));c=mix(c,vec3(1.,.9,.62),smoothstep(.4,.75,x));c=mix(c,vec3(1.,.66,.62),smoothstep(.72,1.,x));return mix(vec3(dot(c,vec3(.33))),c,.62);}
  `;
  const make = (cv, fs) => {
    const gl = cv.getContext('webgl', { premultipliedAlpha: false, alpha: true });
    if (!gl) return null;
    const sh = (t, s) => { const o = gl.createShader(t); gl.shaderSource(o, s); gl.compileShader(o); if (!gl.getShaderParameter(o, gl.COMPILE_STATUS)) throw gl.getShaderInfoLog(o); return o; };
    const pr = gl.createProgram(); gl.attachShader(pr, sh(gl.VERTEX_SHADER, VS)); gl.attachShader(pr, sh(gl.FRAGMENT_SHADER, COMMON + fs)); gl.linkProgram(pr); gl.useProgram(pr);
    gl.bindBuffer(gl.ARRAY_BUFFER, gl.createBuffer()); gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1,-1,3,-1,-1,3]), gl.STATIC_DRAW);
    const loc = gl.getAttribLocation(pr, 'p'); gl.enableVertexAttribArray(loc); gl.vertexAttribPointer(loc, 2, gl.FLOAT, false, 0, 0);
    const u = new Proxy({}, { get: (c, k) => c[k] || (c[k] = gl.getUniformLocation(pr, k)) });
    const size = () => { const d = innerWidth < 760 ? 1 : Math.min(devicePixelRatio || 1, 1.5); cv.width = Math.round(cv.clientWidth * d); cv.height = Math.round(cv.clientHeight * d); gl.viewport(0, 0, cv.width, cv.height); };
    size(); addEventListener('resize', size);
    const tex = img => { const t = gl.createTexture(); gl.bindTexture(gl.TEXTURE_2D, t); gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL, true);
      gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGB, gl.RGB, gl.UNSIGNED_BYTE, img);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR); gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
      gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE); gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE); return t; };
    return { gl, u, tex, draw: () => gl.drawArrays(gl.TRIANGLES, 0, 3) };
  };
  const load = src => new Promise((ok, no) => { const i = new Image(); i.onload = () => ok(i); i.onerror = no; i.src = src; });
  return { make, load };
})();

/* ---------- the window that changes: two screenshots and a band of moonlight between them ---------- */
const MORPH_FS = `
  uniform sampler2D A, B; uniform float t, kind, T; uniform vec2 c, R;
  varying vec2 v;
  void main(){
    vec2 uv=v; float asp=R.x/R.y;
    float edge;
    if(kind<.5){ float x0=mix(-.25,1.25,t); edge=uv.x+.06*(uv.y-.5)-x0+ (fbm(vec2(uv.y*6.,T*.3))-.5)*.05; }
    else { float r=mix(0.,1.9,t); edge=r-length((uv-c)*vec2(asp,1.)) + (fbm(vec2(atan(uv.y-c.y,uv.x-c.x)*3.,T*.3))-.5)*.05; edge=-edge; }
    float w=.024;
    float glow=exp(-pow(edge/w,2.));
    float mixB=smoothstep(w*.4,-w*.4,edge);
    vec2 off=vec2(glow*.004,0.);
    vec3 a=texture2D(A,uv+off).rgb, b=texture2D(B,uv-off).rgb;
    vec3 col=mix(a,b,mixB);
    float sx=clamp(edge/(w*2.2)*.5+.5,0.,1.);
    vec3 g=mix(spec(sx),spec(sx)*spec(sx)*1.6,.5)*glow*(.45+.8*fbm(vec2(uv.y*90.,T*2.)));
    float st=step(h(gl_FragCoord.xy+floor(T*14.)),dot(g,vec3(.33))*2.);
    col+=mix(g,g*st*1.4,.55)*.72;
    gl_FragColor=vec4(col,1.);
  }`;

function Morph(cv, srcs, kind) {
  const ctx = GL.make(cv, MORPH_FS);
  const st = { from: 0, to: 0, t: 0, c: [.5, .5], ready: false, texs: [] };
  if (!ctx) return st;
  Promise.all(srcs.map(GL.load)).then(imgs => { st.texs = imgs.map(ctx.tex); st.ready = true; cv.classList.add('live'); });
  st.draw = T => {
    if (!st.ready) return;
    const { gl, u } = ctx;
    gl.activeTexture(gl.TEXTURE0); gl.bindTexture(gl.TEXTURE_2D, st.texs[st.from]); gl.uniform1i(u.A, 0);
    gl.activeTexture(gl.TEXTURE1); gl.bindTexture(gl.TEXTURE_2D, st.texs[st.to]); gl.uniform1i(u.B, 1);
    gl.uniform1f(u.t, st.t); gl.uniform1f(u.kind, kind); gl.uniform1f(u.T, T); gl.uniform2f(u.c, st.c[0], st.c[1]); gl.uniform2f(u.R, cv.width, cv.height);
    ctx.draw();
  };
  return st;
}

/* ---------- section: one window, many modes (scroll moves through them) ---------- */
(() => {
  const sec = document.getElementById('modes'); if (!sec) return;
  const stage = sec.querySelector('.stage'), cv = sec.querySelector('canvas'), fb = sec.querySelector('img.fb');
  const tabs = [...sec.querySelectorAll('.mtabs button')], desc = sec.querySelector('.mdesc');
  const keys = tabs.map(b => b.dataset.k);
  const m = Morph(cv, keys.map(k => IMG(k)), 0);
  let cur = -1;
  const setMode = (i, from, t) => {
    if (i !== cur) {
      cur = i; tabs.forEach((b, j) => b.setAttribute('aria-selected', j === i));
      desc.textContent = tabs[i].dataset.d; stage.dataset.mode = keys[i];
      if (!m.ready) fb.src = IMG(keys[i]);
    }
    m.from = from; m.to = from === i ? i : i; m.t = t;
  };
  const progress = () => { const r = sec.getBoundingClientRect(); return Math.min(1, Math.max(0, -r.top / (r.height - innerHeight))); };
  const update = () => {
    if (reduce) return;
    const s = progress() * (keys.length - 1), i = Math.min(keys.length - 1, Math.floor(s)), f = s - i;
    const t = Math.min(1, Math.max(0, (f - .72) / .25));
    const tt = t * t * (3 - 2 * t);
    if (i < keys.length - 1 && tt > 0) { m.from = i; m.to = i + 1; m.t = tt; setMode(tt > .5 ? i + 1 : i, i, tt); m.from = i; m.to = i + 1; }
    else { m.from = i; m.to = i; m.t = 0; setMode(i, i, 0); }
  };
  tabs.forEach((b, j) => b.addEventListener('click', () => {
    if (reduce) { m.from = m.to = j; m.t = 0; setMode(j, j, 0); return; }
    const r = sec.getBoundingClientRect(), span = r.height - innerHeight;
    scrollTo({ top: scrollY + r.top + span * (j / (keys.length - 1)), behavior: 'smooth' });
  }));
  setMode(0, 0, 0);
  let vis = false; new IntersectionObserver(e => { vis = e[0].isIntersecting; }).observe(sec);
  Clock.add(T => { if (!vis) return; update(); m.draw && m.draw(T); });
})();

/* ---------- section: looks, a round wipe of moonlight from where you click ---------- */
(() => {
  const sec = document.getElementById('themes'); if (!sec) return;
  const cv = sec.querySelector('canvas'), btns = [...sec.querySelectorAll('.looks button')], fb = sec.querySelector('img.fb');
  const keys = btns.map(b => b.dataset.k);
  const m = Morph(cv, keys.map(k => IMG(k)), 1);
  let cur = 0, anim = null;
  const go = (to, c) => {
    if (to === cur && !anim) return;
    btns.forEach((b, j) => b.setAttribute('aria-pressed', j === to));
    if (!m.ready || reduce) { cur = to; m.from = m.to = to; m.t = 0; fb.src = IMG(keys[to]); return; }
    m.from = cur; m.to = to; m.c = [.5, -.55]; anim = { start: performance.now() }; cur = to;
  };
  btns.forEach((b, j) => b.addEventListener('click', () => go(j)));
  cv.parentElement.addEventListener('click', e => {
    const r = cv.getBoundingClientRect();
    go((cur + 1) % keys.length, [(e.clientX - r.left) / r.width, 1 - (e.clientY - r.top) / r.height]);
  });
  let vis = false, shown = false;
  new IntersectionObserver(e => { vis = e[0].isIntersecting; if (vis && !shown && !reduce) { shown = true; setTimeout(() => go(1, [.2, .8]), 900); } }, { threshold: .5 }).observe(cv);
  Clock.add((T, now) => {
    if (!vis) return;
    if (anim) { const k = Math.min(1, (now - anim.start) / 1300); m.t = 1 - Math.pow(1 - k, 3); if (k >= 1) { anim = null; m.from = m.to = cur; m.t = 0; } }
    m.draw && m.draw(T);
  });
})();

/* ---------- closing: moonlight on night water, with the bow mirrored in it ---------- */
(() => {
  const cv = document.getElementById('water'); if (!cv) return;
  const ctx = GL.make(cv, `
    uniform float T; uniform vec2 R; varying vec2 v;
    void main(){
      vec2 uv=v; float asp=R.x/R.y; vec2 p=vec2((uv.x-.5)*asp,uv.y);
      float hz=.38;
      vec3 col=vec3(.027,.031,.043);
      if(uv.y>hz){
        float y=uv.y-hz;
        vec2 c=vec2(0.,hz-.62); float L=length(p-c), r=.95; float d=(L-r)/.05;
        float ang=atan(p.y-c.y,p.x-c.x);
        float bow=exp(-d*d*2.2)*smoothstep(.1,.6,sin(ang))*smoothstep(hz,hz+.07,uv.y)*(.3+.9*pow(fbm(vec2(ang*90.,d*2.-T*.12)),1.6)*1.6)*.55;
        col+=spec(clamp(d*.5+.5,0.,1.))*bow;
        col+=vec3(.7,.78,1.)*exp(-length(vec2(p.x,(uv.y-.8)*1.6))*7.)*.18;
      } else {
        float depth=(hz-uv.y)/hz;
        float persp=1./(depth*.9+.08);
        vec2 q=vec2(p.x*persp*1.4, (hz-uv.y)*persp*4.);
        float rip=fbm(q*vec2(1.,3.)+vec2(0.,-T*.35))+.5*fbm(q*vec2(3.,9.)-vec2(T*.1,T*.6));
        float path=exp(-pow(p.x/(.03+depth*.3),2.));
        float sp=n(q*vec2(46.,210.)+vec2(T*.4,-T*1.6)); float glit=smoothstep(.82,.98,sp*.62+rip*.5)*path*smoothstep(1.,.5,depth)*smoothstep(0.,.05,hz-uv.y);
        col+=vec3(.82,.88,1.)*glit*.8+vec3(.6,.7,.9)*path*.035;
        float c2=hz+(hz-uv.y); vec2 pr=vec2(p.x,c2); vec2 c=vec2(0.,hz-.62); float L=length(pr-c), d=(L-.95)/.07;
        float ang=atan(pr.y-c.y,pr.x-c.x);
        col+=spec(clamp(d*.5+.5,0.,1.))*exp(-d*d*2.)*smoothstep(.1,.6,sin(ang))*.22*(.4+rip*.8)*(1.-depth*.6);
        col+=vec3(.5,.6,.8)*.03*(1.-depth);
      }
      col+=vec3(.55,.65,.85)*exp(-pow((uv.y-hz)/.022,2.))*.07;
      float l=dot(col-vec3(.027,.031,.043),vec3(.333));
      float g=h(gl_FragCoord.xy+floor(T*14.));
      col=mix(col,vec3(.027,.031,.043)+(col-vec3(.027,.031,.043))*step(g,l*2.4)*1.3,.45);
      gl_FragColor=vec4(col,1.);
    }`);
  if (!ctx) { cv.remove(); return; }
  let vis = false; new IntersectionObserver(e => { vis = e[0].isIntersecting; }).observe(cv);
  const draw = T => { ctx.gl.uniform1f(ctx.u.T, T); ctx.gl.uniform2f(ctx.u.R, cv.width, cv.height); ctx.draw(); };
  if (reduce) { draw(8); return; }
  Clock.add(T => { if (vis) draw(T); });
})();

/* the nav takes a backdrop once the page moves; the race runs once when it comes into view */
(() => {
  const nav = document.querySelector('.nav');
  Clock.add(() => nav.classList.toggle('solid', scrollY > 40));
  const race = document.getElementById('race');
  if (race) new IntersectionObserver((e, o) => { if (e[0].isIntersecting) { race.classList.add('go'); o.disconnect(); } }, { threshold: .5 }).observe(race);
})();

/* lists rise in one by one when they come into view */
document.querySelectorAll('[data-reveal]').forEach(el => {
  [...el.children].forEach((c, i) => c.style.setProperty('--i', i));
  new IntersectionObserver((e, o) => { if (e[0].isIntersecting) { el.classList.add('in'); o.disconnect(); } }, { threshold: .15 }).observe(el);
});

/* the road: moonlight fills the line with the scroll, but only up to the latest release; the future stays grey */
(() => {
  const line = document.getElementById('line'); if (!line) return;
  const items = [...line.children], done = items.filter(li => li.classList.contains('done'));
  const dotY = li => li.offsetTop + 29;  // the dot's centre: li top + ::before top (23) + half its size (6)
  const stop = () => dotY(done[done.length - 1]) / line.offsetHeight;
  const set = p => { line.style.setProperty('--p', p); done.forEach(li => li.classList.toggle('lit', dotY(li) <= p * line.offsetHeight + 1)); };
  if (reduce) { set(stop()); return; }
  let vis = false; new IntersectionObserver(e => { vis = e[0].isIntersecting; }).observe(line);
  Clock.add(() => {
    if (!vis) return;
    const r = line.getBoundingClientRect();
    set(Math.min(stop(), Math.max(0, (innerHeight * .62 - r.top) / r.height)));
  });
})();

/* no-GL and the first frame: every window shows its first picture as a plain image */
document.querySelectorAll('img[data-fb]').forEach(i => { if (!i.getAttribute('src')) i.src = i.classList.contains('peek') ? IMAGES[i.dataset.fb] : IMG(i.dataset.fb); });
