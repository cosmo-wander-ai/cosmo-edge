import assert from 'node:assert/strict'
import test from 'node:test'
import { selectedMediaFiles, buildMediaArchive } from '../src/views/box/eventQuery/eventMediaArchive.js'

test('batch selection uses current records and only the requested event media', () => {
  const rows = [
    { id: 'other', fullPicture: '/unselected.jpg' },
    { id: '../a', fullPicture: '/full.jpg', detectedPicture: '/full.jpg', video: '/clip.mp4' },
    { id: 'b', detectedPicture: '/crop.png', video: '', property: { baseImageUrl: '/library.jpg' } }
  ]
  const selected = ['../a', 'b', 'stale']
  const all = selectedMediaFiles(rows, selected, 'all')
  assert.deepEqual(all.map(file => file.url), ['/full.jpg', '/clip.mp4', '/crop.png'])
  assert.deepEqual(all.map(file => file.name), ['2____a/full', '2____a/video', '3_b/capture'])
  assert.deepEqual(selectedMediaFiles(rows, selected, 'videos'), [all[1]])
  assert.deepEqual(selectedMediaFiles(rows, selected, 'images'), [all[0], all[2]])
  assert.deepEqual(selectedMediaFiles(rows, [], 'all'), [])
})

test('an expired, empty or non-media response does not discard available files', async t => {
  const responses = [
    new Response('photo bytes', { headers: { 'Content-Type': 'image/jpeg' } }),
    new Response('', { status: 404 }),
    new Response('<html/>', { headers: { 'Content-Type': 'text/html' } }),
    new Response(new Uint8Array()),
    new Response('video bytes', { headers: { 'Content-Type': 'application/octet-stream' } })
  ]
  t.mock.method(globalThis, 'fetch', async () => responses.shift())
  const rows = [
    { id: 1, fullPicture: 'a', video: 'b' },
    { id: 2, fullPicture: 'c', detectedPicture: 'd', video: 'e.mp4?token=1' }
  ]
  const files = selectedMediaFiles(rows, [1, 2], 'all')
  const progress = []
  const result = await buildMediaArchive(files, new AbortController().signal, n => progress.push(n))
  assert.equal(result.saved, 2)
  assert.equal(result.failed, 3)
  assert.deepEqual(progress, [1, 2, 3, 4, 5])
  const bytes = Buffer.from(await result.archive.arrayBuffer())
  assert.equal(bytes.readUInt32LE(0), 0x04034b50)
  assert.equal(bytes.readUInt16LE(bytes.length - 12), 2, 'ZIP directory contains both successful files')
  for (const text of ['1_1/full.jpg', '2_2/video.mp4', 'photo bytes', 'video bytes']) assert.ok(bytes.includes(text))
  assert.ok(!bytes.includes('token=1'))
})

test('all failures yield no archive and cancellation terminates the batch', async t => {
  const files = [{ url: 'ignored', name: '1/full', type: 'image' }]
  t.mock.method(globalThis, 'fetch', async () => { throw new Error('offline') })
  const controller = new AbortController()
  assert.deepEqual(await buildMediaArchive(files, controller.signal, () => {}), { archive: null, saved: 0, failed: 1 })
  controller.abort()
  await assert.rejects(buildMediaArchive(files, controller.signal, () => {}))
})
