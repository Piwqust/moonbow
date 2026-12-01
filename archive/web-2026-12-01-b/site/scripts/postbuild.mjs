#!/usr/bin/env node
// Verifies the built HTML's inline pre-paint script hash matches site/deploy/Caddyfile,
// and updates the Caddyfile hash automatically if it changed during build.
import { createHash } from 'node:crypto';
import { existsSync, readFileSync, writeFileSync } from 'node:fs';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const SITE = resolve(dirname(fileURLToPath(import.meta.url)), '..');
const htmlPath = join(SITE, 'dist', 'index.html');
const caddyPath = join(SITE, 'deploy', 'Caddyfile');

if (!existsSync(htmlPath)) {
  console.error('postbuild: dist/index.html not found');
  process.exit(1);
}

const html = readFileSync(htmlPath, 'utf8');
const headMatch = html.match(/<head>([\s\S]*?)<\/head>/i);
const head = headMatch ? headMatch[1] : '';
const scripts = [...head.matchAll(/<script(?![^>]*\bsrc=)(?![^>]*\btype=["']application\/ld\+json["'])[^>]*>([\s\S]*?)<\/script>/gi)];

if (scripts.length !== 1) {
  console.warn(`postbuild: expected 1 inline head script, found ${scripts.length}`);
} else {
  const digest = createHash('sha256').update(scripts[0][1], 'utf8').digest('base64');
  const token = `'sha256-${digest}'`;
  if (existsSync(caddyPath)) {
    const caddy = readFileSync(caddyPath, 'utf8');
    const updated = caddy.replace(/'sha256-[A-Za-z0-9+/=]+'/, token);
    if (updated !== caddy) {
      writeFileSync(caddyPath, updated, 'utf8');
      console.log(`postbuild: updated Caddyfile CSP script hash -> ${token}`);
    } else {
      console.log(`postbuild: Caddyfile CSP script hash verified (${token})`);
    }
  }
}
