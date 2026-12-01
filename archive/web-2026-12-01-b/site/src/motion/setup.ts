import { gsap } from 'gsap';
import { onPage, onScroll, setTransition, ease, prefersReducedMotion } from '../engine';
import { startIdle } from './idle';
import { startTimeline } from './timeline';
import { initHeroStage } from '../client/hero-stage';
import { initColoristBench } from '../client/spectrum/bench';
import { initSoundBench } from '../client/sound/bench';

export function setupMotion() {
  startIdle();
  startTimeline();

  setTransition({
    leave: (c) =>
      gsap
        .timeline()
        .set(c, { autoAlpha: 1 })
        .fromTo(
          c.querySelector('.curtain__panel'),
          { clipPath: 'inset(100% 0% 0% 0%)' },
          { clipPath: 'inset(0% 0% 0% 0%)', duration: 0.34, ease: ease.inOut },
        ),
    enter: (c) =>
      gsap
        .timeline()
        .to(c.querySelector('.curtain__panel'), {
          clipPath: 'inset(0% 0% 100% 0%)',
          duration: 0.38,
          ease: ease.inOut,
        })
        .set(c, { autoAlpha: 0 }),
  });

  let lastY = 0;
  onScroll(({ y }) => {
    const header = document.querySelector<HTMLElement>('.site-header');
    if (!header) return;
    header.classList.toggle('is-scrolled', y > 24);
    if (Math.abs(y - lastY) > 6) {
      document.documentElement.classList.toggle('header-compact', y > 240 && y > lastY);
      lastY = y;
    }
  });

  onPage(() => {
    const cleanups: (() => void)[] = [];

    const stage = document.querySelector<HTMLElement>('[data-hero-stage]');
    if (stage) cleanups.push(initHeroStage(stage));

    const colorist = document.querySelector<HTMLElement>('[data-colorist-bench]');
    if (colorist) cleanups.push(initColoristBench(colorist));

    const sound = document.querySelector<HTMLElement>('[data-sound-bench]');
    if (sound) cleanups.push(initSoundBench(sound));

    // Chapter 05: Workspace Index List -> Live Screen Preview
    const ws = document.querySelector<HTMLElement>('[data-workspace-index]');
    if (ws) {
      const items = [...ws.querySelectorAll<HTMLButtonElement>('[data-ws-item]')];
      const frames = [...ws.querySelectorAll<HTMLElement>('[data-ws-frame]')];
      const caption = ws.querySelector<HTMLElement>('[data-ws-caption]');
      const reduced = prefersReducedMotion();

      items.forEach((btn) => {
        const activate = () => {
          const id = btn.dataset.wsItem;
          items.forEach((b) => b.setAttribute('aria-pressed', String(b === btn)));
          if (caption && btn.dataset.caption) caption.textContent = btn.dataset.caption;
          frames.forEach((f) => {
            const match = f.dataset.wsFrame === id;
            f.hidden = !match;
            if (match && !reduced) {
              gsap.fromTo(f, { autoAlpha: 0, scale: 1.012 }, { autoAlpha: 1, scale: 1, duration: 0.36, ease: ease.out });
            }
          });
        };
        btn.addEventListener('click', activate);
        cleanups.push(() => btn.removeEventListener('click', activate));
      });
    }

    // Copy buttons (Scoop command)
    document.querySelectorAll<HTMLButtonElement>('[data-copy]').forEach((btn) => {
      const onCopy = async () => {
        const val = btn.dataset.copy || '';
        try {
          await navigator.clipboard.writeText(val);
          const orig = btn.dataset.copyLabel || btn.textContent || '';
          btn.dataset.copyLabel = orig;
          btn.textContent = btn.dataset.copiedLabel || 'Copied';
          btn.classList.add('is-copied');
          setTimeout(() => {
            btn.textContent = orig;
            btn.classList.remove('is-copied');
          }, 1600);
        } catch {
          /* clipboard unavailable */
        }
      };
      btn.addEventListener('click', onCopy);
      cleanups.push(() => btn.removeEventListener('click', onCopy));
    });

    // Bay tab switches
    document.querySelectorAll<HTMLElement>('[data-bay-tabs]').forEach((wrap) => {
      const tabs = [...wrap.querySelectorAll<HTMLButtonElement>('[data-bay-tab]')];
      const panels = [...wrap.querySelectorAll<HTMLElement>('[data-bay-panel]')];
      tabs.forEach((tab) => {
        const onSwitch = () => {
          const id = tab.dataset.bayTab;
          tabs.forEach((t) => t.setAttribute('aria-selected', String(t === tab)));
          panels.forEach((p) => {
            const match = p.dataset.bayPanel === id;
            p.hidden = !match;
            if (match && !prefersReducedMotion()) {
              gsap.fromTo(p, { autoAlpha: 0, y: 6 }, { autoAlpha: 1, y: 0, duration: 0.28, ease: ease.soft });
            }
          });
        };
        tab.addEventListener('click', onSwitch);
        cleanups.push(() => tab.removeEventListener('click', onSwitch));
      });
    });

    // Accessible Mobile Menu Drawer
    const menuBtn = document.querySelector<HTMLButtonElement>('[data-menu-btn]');
    const drawer = document.querySelector<HTMLElement>('[data-menu-drawer]');
    if (menuBtn && drawer) {
      const closeBtn = drawer.querySelector<HTMLButtonElement>('[data-menu-close]');
      const toggleMenu = (open: boolean) => {
        menuBtn.setAttribute('aria-expanded', String(open));
        drawer.hidden = !open;
        document.documentElement.classList.toggle('menu-open', open);
        if (open) drawer.querySelector<HTMLElement>('a, button')?.focus();
        else menuBtn.focus();
      };
      const onOpen = () => toggleMenu(true);
      const onClose = () => toggleMenu(false);
      const onKey = (e: KeyboardEvent) => {
        if (e.key === 'Escape' && !drawer.hidden) toggleMenu(false);
      };
      const onLink = (e: Event) => {
        if ((e.target as HTMLElement).closest('a')) toggleMenu(false);
      };
      menuBtn.addEventListener('click', onOpen);
      closeBtn?.addEventListener('click', onClose);
      drawer.addEventListener('click', onLink);
      document.addEventListener('keydown', onKey);
      cleanups.push(() => {
        menuBtn.removeEventListener('click', onOpen);
        closeBtn?.removeEventListener('click', onClose);
        drawer.removeEventListener('click', onLink);
        document.removeEventListener('keydown', onKey);
        document.documentElement.classList.remove('menu-open');
      });
    }

    return () => cleanups.forEach((fn) => fn());
  });
}
