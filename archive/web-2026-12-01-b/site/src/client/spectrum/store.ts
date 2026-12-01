// The frame the visitor is looking at, shared by the scene above and the colorist's bench below.
import type { Source } from './frames';

type Listener = (s: Source) => void;
let current: Source | null = null;
const listeners = new Set<Listener>();

export const frameStore = {
  get current() { return current; },
  set(s: Source) {
    current = s;
    listeners.forEach((l) => l(s));
  },
  subscribe(l: Listener) {
    listeners.add(l);
    if (current) l(current);
    return () => listeners.delete(l);
  },
};
