import { readdirSync, readFileSync } from 'node:fs'

// Check tutorial coverage here. Wording cannot establish compiler or device support.
const terms = [
  '.onnx', '.bmodel', 'model.nn', '.rknn',
  ...readdirSync('data/resource')
    .filter(name => /^aiboxresource_(bm|cv)\d/i.test(name))
    .map(name => name.slice('aiboxresource_'.length)),
  ...readdirSync('config/rknn/platforms')
    .filter(name => name.endsWith('.json'))
    .map(name => JSON.parse(readFileSync(`config/rknn/platforms/${name}`, 'utf8')).chip)
]

for (const root of ['docs', 'docs/en']) {
  const file = `${root}/tutorials/05-model-porting/model-porting.md`
  const text = readFileSync(file, 'utf8').toLowerCase()
  const missing = terms.filter(term => !text.includes(term.toLowerCase()))
  if (missing.length) {
    console.error(`${file} is missing ${missing.join(', ')}`)
    process.exitCode = 1
  }
}
