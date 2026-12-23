#!/usr/bin/env node
/**
 * Zero-dependency bundler that prepares Chrome/Edge MV3 (`dist/chrome`)
 * and Firefox MV3 (`dist/firefox`) unpacked extension directories.
 */
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.dirname(fileURLToPath(import.meta.url));
const distDir = path.join(root, 'dist');
const sharedAssets = ['icons', 'background', 'lib', 'popup', 'README.md'];

function copyRecursive(src, dst) {
  const stat = fs.statSync(src);
  if (stat.isDirectory()) {
    fs.mkdirSync(dst, { recursive: true });
    for (const entry of fs.readdirSync(src)) {
      copyRecursive(path.join(src, entry), path.join(dst, entry));
    }
  } else {
    fs.mkdirSync(path.dirname(dst), { recursive: true });
    fs.copyFileSync(src, dst);
  }
}

function buildTarget(name, manifestFile) {
  const targetDir = path.join(distDir, name);
  fs.rmSync(targetDir, { recursive: true, force: true });
  fs.mkdirSync(targetDir, { recursive: true });

  const manifestRaw = fs.readFileSync(path.join(root, manifestFile), 'utf8');
  // Validate JSON syntax before writing
  const parsed = JSON.parse(manifestRaw);
  if (parsed.manifest_version !== 3) {
    throw new Error(`${manifestFile} must declare manifest_version 3`);
  }
  fs.writeFileSync(path.join(targetDir, 'manifest.json'), manifestRaw, 'utf8');

  for (const item of sharedAssets) {
    copyRecursive(path.join(root, item), path.join(targetDir, item));
  }
  console.log(`Built ${name} extension -> ${targetDir}`);
}

buildTarget('chrome', 'manifest.json');
buildTarget('firefox', 'manifest.firefox.json');
