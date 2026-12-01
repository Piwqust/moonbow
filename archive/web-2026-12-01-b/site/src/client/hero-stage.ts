import { gsap } from 'gsap';
import { ease, prefersReducedMotion } from '../engine';

export function initHeroStage(root: HTMLElement): () => void {
  const tabs = [...root.querySelectorAll<HTMLButtonElement>('[data-stage-tab]')];
  const frames = [...root.querySelectorAll<HTMLElement>('[data-stage-frame]')];
  const telemetry = root.querySelector<HTMLElement>('[data-stage-telemetry]');
  const caption = root.querySelector<HTMLElement>('[data-stage-caption]');
  const seekFill = root.querySelector<HTMLElement>('[data-stage-seekfill]');
  const cleanups: (() => void)[] = [];
  const reduced = prefersReducedMotion();

  function activate(index: number) {
    const tab = tabs[index];
    if (!tab) return;
    const mode = tab.dataset.stageTab;

    tabs.forEach((t, i) => {
      const on = i === index;
      t.setAttribute('aria-selected', String(on));
      t.tabIndex = on ? 0 : -1;
    });

    if (seekFill) {
      const pct = tabs.length > 1 ? ((index + 0.5) / tabs.length) * 100 : 100;
      seekFill.style.width = `${pct.toFixed(1)}%`;
    }
    if (telemetry && tab.dataset.telemetry) telemetry.textContent = tab.dataset.telemetry;
    if (caption && tab.dataset.caption) caption.textContent = tab.dataset.caption;

    frames.forEach((frame) => {
      const match = frame.dataset.stageFrame === mode;
      if (match) {
        frame.hidden = false;
        if (!reduced) {
          gsap.fromTo(
            frame,
            { autoAlpha: 0, clipPath: 'inset(0% 0% 2% 0%)', scale: 1.01 },
            { autoAlpha: 1, clipPath: 'inset(0% 0% 0% 0%)', scale: 1, duration: 0.38, ease: ease.out, overwrite: true },
          );
        }
      } else {
        frame.hidden = true;
      }
    });
  }

  tabs.forEach((tab, idx) => {
    const onClick = () => activate(idx);
    const onKey = (e: KeyboardEvent) => {
      if (e.key === 'ArrowRight') {
        const next = (idx + 1) % tabs.length;
        activate(next);
        tabs[next].focus();
        e.preventDefault();
      } else if (e.key === 'ArrowLeft') {
        const prev = (idx - 1 + tabs.length) % tabs.length;
        activate(prev);
        tabs[prev].focus();
        e.preventDefault();
      }
    };
    tab.addEventListener('click', onClick);
    tab.addEventListener('keydown', onKey);
    cleanups.push(() => {
      tab.removeEventListener('click', onClick);
      tab.removeEventListener('keydown', onKey);
    });
  });

  return () => cleanups.forEach((f) => f());
}
