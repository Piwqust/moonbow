// The whole client of the site: one classic script (scripts/build-client.mjs).
import { gsap } from 'gsap';
import { initScene } from './spectrum/scene';

gsap.ticker.lagSmoothing(0);

function boot() {
  document.querySelectorAll<HTMLElement>('[data-scene]').forEach((el) => initScene(el));
}
if (document.readyState === 'loading') document.addEventListener('DOMContentLoaded', boot, { once: true });
else boot();
