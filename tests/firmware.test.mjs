import test from 'node:test';
import { execFileSync } from 'node:child_process';
import { mkdtempSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';

test('núcleo C++ do firmware: comando, sessão e watchdog reais', () => {
  const dir = mkdtempSync(join(tmpdir(), 'rover-bridge-'));
  try {
    const output = join(dir,'bridge-test');
    execFileSync('g++', ['-std=c++11','-Wall','-Wextra','-Werror',fileURLToPath(new URL('./bridge_test.cpp',import.meta.url)),'-o',output]);
    execFileSync(output);
  } finally { rmSync(dir,{recursive:true,force:true}); }
});
