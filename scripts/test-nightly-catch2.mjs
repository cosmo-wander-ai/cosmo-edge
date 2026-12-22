import assert from 'node:assert/strict'
import { copyFileSync, mkdtempSync, writeFileSync, rmSync, mkdirSync, readdirSync, readFileSync } from 'node:fs'
import { join } from 'node:path'
import { tmpdir } from 'node:os'
import { spawnSync } from 'node:child_process'

const script = new URL('../test/run-nightly-catch2.sh', import.meta.url)
const names = ['normal case', 'comma, name', 'quote " name', 'back\\slash name']
// Fixed expectations independent of the tested shell implementation.
const expected = ['"normal case"', '"comma\\, name"', '"quote \\" name"', '"back\\\\slash name"'].sort()
function readFilters(dir) {
  return readdirSync(dir).filter(name => name.endsWith('.filter'))
    .flatMap(name => readFileSync(join(dir, name), 'utf8').trim().split('\n')).sort()
}

function exercise(status, shardVerdict, bisectVerdict, empty = false) {
  const dir = mkdtempSync(join(tmpdir(), 'nightly contracts '))
  try {
    // Mirror the artifact layout on a device without a source checkout.
    mkdirSync(join(dir, 'test-fixtures'))
    const scriptPath = 'test-fixtures/run-nightly-catch2.sh'
    copyFileSync(script, join(dir, scriptPath))
    mkdirSync(join(dir, 'bin'))
    writeFileSync(join(dir, 'bin/timeout'), '#!/bin/bash\nwhile [[ "$1" != ./cosmo-tests ]]; do shift; done\nexec "$@"\n', { mode: 0o755 })
    writeFileSync(join(dir, 'cosmo-tests'), `#!/usr/bin/env python3
import os, sys
if '--list-tests' in sys.argv:
 print(${JSON.stringify(empty ? '' : names.join('\n'))})
 sys.exit(0)
sys.exit(int(os.environ['FAKE_STATUS']))
`, { mode: 0o755 })
    const result = spawnSync('bash', [scriptPath], { cwd: dir, encoding: 'utf8', timeout: 15000,
      env: { ...process.env,
        COSMO_CATCH2_RESULTS_DIR: 'test-results/catch2', COSMO_CATCH2_REPORTER: 'compact',
        COSMO_CATCH2_SHARD_TIMEOUT_SECONDS: '120', COSMO_TEST_CASE_TIMEOUT_SECONDS: '120',
        COSMO_CANDIDATE_RUNTIME_DIR: dir, COSMO_SOPHON_LD_LIBRARY_PATH: dir,
        RUNNER_TEMP: dir, COSMO_CATCH2_SHARDS: '2', PATH: `${dir}/bin:${process.env.PATH}`, FAKE_STATUS: String(status) } })
    assert.ifError(result.error)
    assert.equal(result.status, status === 0 && !empty ? 0 : 1, 'Catch2 final status contract: ' + result.stdout + result.stderr)
    const results = join(dir, 'test-results/catch2')
    if (empty) {
      assert.match(result.stderr, /No Catch2 test cases found/)
      assert.deepEqual(readdirSync(join(results, 'shards')), [], 'zero tests must not run shards')
      return
    }
    assert.deepEqual(readFilters(join(results, 'shards')), expected, 'literal Catch2 names must round-trip')
    assert.deepEqual(readFilters(join(results, 'bisect')), bisectVerdict ? expected : [], 'bisect uses the same literal names')
    const verdicts = readFileSync(join(results, 'summary.txt'), 'utf8').trim().split('\n')
      .map(line => line.split('\t').slice(0, 2).join('\t'))
    assert.deepEqual(verdicts, [
      ...Array(2).fill(`SHARD\t${shardVerdict}`),
      ...Array(bisectVerdict ? names.length : 0).fill(`BISECT\t${bisectVerdict}`),
    ])
  } finally { rmSync(dir, { recursive: true, force: true }) }
}
exercise(0, 'PASS')
exercise(42, 'FAIL')
exercise(124, 'TIMEOUT', 'TIMEOUT')
exercise(137, 'TIMEOUT', 'TIMEOUT')
exercise(139, 'CRASH(139)', 'FAIL(139)')
exercise(0, undefined, undefined, true)
console.log('Nightly shell success, escaping, failure, timeout, crash and zero-test contracts passed')
