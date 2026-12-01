import { gsap } from 'gsap';
import { onPage, onScroll, prefersReducedMotion } from '../engine';
import { idle } from './idle';

const TOTAL_SECONDS = 280; // 04:40 runtime along the Signal Timeline

function formatSmpte(seconds: number, frameOffset = 0): string {
  const clamped = Math.max(0, Math.min(TOTAL_SECONDS, seconds));
  const mins = Math.floor(clamped / 60);
  const secs = Math.floor(clamped % 60);
  const frames = Math.floor(((clamped % 1) * 24 + frameOffset) % 24);
  return `00:${String(mins).padStart(2, '0')}:${String(secs).padStart(2, '0')}:${String(frames).padStart(2, '0')}`;
}

export function startTimeline() {
  let currentProgress = 0;

  onScroll(({ progress }) => {
    currentProgress = progress;
  });

  onPage(() => {
    const bar = document.querySelector<HTMLElement>('[data-timeline-bar]');
    const tc = document.querySelector<HTMLElement>('[data-timeline-tc]');
    const pulse = document.querySelector<HTMLElement>('[data-timeline-pulse]');
    const reduced = prefersReducedMotion();

    const apply = (p: number, idleTick = 0) => {
      if (bar) {
        const visualScale = Math.max(0.015, Math.min(1, p));
        bar.style.transform = `scaleX(${visualScale.toFixed(4)})`;
      }
      if (tc) {
        tc.textContent = formatSmpte(p * TOTAL_SECONDS, idleTick);
      }
      if (pulse && !reduced) {
        const glow = 0.55 + 0.45 * Math.sin(idle.t * 2.2);
        pulse.style.opacity = glow.toFixed(3);
      }
    };

    apply(currentProgress, 0);
    if (reduced) return;

    const tick = () => {
      const subFrame = Math.floor(idle.t * 2) % 2;
      apply(currentProgress, subFrame);
    };
    gsap.ticker.add(tick);
    return () => gsap.ticker.remove(tick);
  });
}
