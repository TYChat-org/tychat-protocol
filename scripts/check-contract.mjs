// 契约一致性检查：shared/plugin-api.h 里的方法名必须都出现在 docs/plugin-api.md。
//
// 目的不是替代人工评审，而是防止「代码加了个方法，文档忘了写」这种漂移。
// 用法：node scripts/check-contract.mjs

import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dirname, join } from 'node:path';

const root = join(dirname(fileURLToPath(import.meta.url)), '..');

const header = readFileSync(join(root, 'shared/plugin-api.h'), 'utf8');
const doc = readFileSync(join(root, 'docs/plugin-api.md'), 'utf8');

function extractMethods(source) {
  const block = source.match(/namespace methods \{([\s\S]*?)\}\s*\/\/ namespace methods/);
  if (!block) throw new Error('shared/plugin-api.h 里找不到 methods 命名空间');

  return [...block[1].matchAll(/"([^"]+)"/g)].map((m) => m[1]);
}

const methods = extractMethods(header);

// 文档里允许合并写（如 host.config.get/set），所以用子串匹配而不是精确反引号匹配
const missing = methods.filter((name) => !doc.includes(name));

const unique = [...new Set(methods)];

console.log(`契约检查：代码定义 ${unique.length} 个方法名`);

if (missing.length === 0) {
  console.log('  ✓ 全部出现在 docs/plugin-api.md');
  process.exit(0);
}

console.error('  ✗ 以下方法在文档里找不到：');
for (const name of missing) console.error(`      ${name}`);
process.exit(1);
