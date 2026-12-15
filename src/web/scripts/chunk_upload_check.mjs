import assert from 'node:assert/strict'
import { test } from 'node:test'
import { loadBehaviorModule } from './helpers/load_behavior_module.mjs'
import { i18n, mountComponent } from './helpers/mount_behavior_component.mjs'

const file = new File(['abcde'], 'sample.png', { lastModified: 42 })
const ack = (nextChunkIndex, complete = false) => ({
  resData: { uploadId: 'session', nextChunkIndex, complete }
})
const rejection = () => ({ resCode: 0, resMsg: [{ msgCode: 'rejected' }] })

async function uploader(limits, send) {
  const storage = new Map()
  const requests = [], cancelled = [], messages = [], progress = []
  const { default: api } = await loadBehaviorModule('api/countManage.js', {
    mocks: { '@/utils/request': { request: async ({ url, data }) => {
      if (url.endsWith('/uploadCapabilities')) return { resData: limits }
      if (url.endsWith('/cancelUpload')) return cancelled.push(data.uploadId)
      assert.ok(url.endsWith('/uploadTemp'))
      requests.push(data)
      return send(data, requests.length)
    } } }
  })
  const { uploadFileInChunks, UploadPurpose } = await loadBehaviorModule('utils/chunkUpload.js', {
    mocks: {
      '@/i18n': i18n,
      'element-plus': { ElMessage(options) { messages.push(options.message); return { close() {} } } }
    },
    globals: { FormData, localStorage: {
      getItem: key => storage.get(key), setItem: (key, value) => storage.set(key, value),
      removeItem: key => storage.delete(key)
    } }
  })
  const upload = () => uploadFileInChunks(file, {
    api, purpose: UploadPurpose.IMAGE,
    onProgress: event => progress.push(event.percent)
  })
  return { upload, storage, requests, cancelled, messages, progress }
}

test('upload preflight enforces device limits before transmitting any bytes', async () => {
  for (const [limits, code] of [
    [{ maxTotalSize: '4' }, 'uploadFilePolicyLimit'],
    [{ availableForNewUploadsBytes: '0' }, 'storageReserveReached'],
    [{ maxChunkSize: 2, maxChunks: 2 }, 'uploadChunkPolicyLimit'],
    [{ maxEncodedImageBytes: 4 }, 'imageInputTooLarge']
  ]) {
    const run = await uploader(limits)
    await assert.rejects(run.upload(), error => error.resMsg[0].msgCode === code)
    assert.equal(run.requests.length, 0)
  }
})

test('a lost acknowledgement retries the same chunk once and reports accepted bytes', async () => {
  const run = await uploader({ maxChunkSize: '2' }, (data, attempt) => {
    if (attempt === 1) throw new Error('lost acknowledgement')
    const next = Number(data.get('chunkIndex')) + 1
    return ack(next, next === 3)
  })
  const result = await run.upload()
  assert.equal(result.uploadId, 'session')
  const [first, retry, second, last] = run.requests
  assert.equal(first, retry)
  assert.deepEqual(await Promise.all(run.requests.map(data => data.get('file').text())), ['ab', 'ab', 'cd', 'e'])
  assert.equal(first.has('uploadId'), false)
  assert.equal(second.get('uploadId'), 'session')
  assert.equal(last.get('chunkSize'), '1')
  assert.equal(last.get('purpose'), 'image')
  assert.deepEqual(run.progress, [40, 80, 100])
})

test('interrupted uploads keep their request identity and resume at the server offset', async () => {
  const run = await uploader({ maxChunkSize: 2, persistentAcrossRestart: true, resumable: true }, (_, attempt) => {
    if (attempt === 1) return ack(1)
    if (attempt <= 3) throw new Error('offline')
    return attempt === 4 ? ack(2) : ack(3, true)
  })
  await assert.rejects(run.upload(), error => error.uploadCanResume && error.uploadPersistentAcrossRestart)
  assert.equal(run.storage.size, 1)
  assert.deepEqual(run.cancelled, [])
  assert.ok(run.messages.includes('common.uploadInterruptedResumable'))
  assert.equal((await run.upload()).resumed, true)
  assert.ok(run.messages.includes('common.uploadResumed'))
  assert.deepEqual(run.requests.map(data => data.get('chunkIndex')), ['0', '1', '1', '0', '2'])
  const identity = run.requests[0].get('clientRequestId')
  assert.ok(identity && run.requests.every(data => data.get('clientRequestId') === identity))
  assert.equal(run.storage.size, 0)
  assert.deepEqual(run.progress, [40, 80, 100])
})

test('a business rejection cancels the staged upload without retrying', async () => {
  const error = rejection()
  const run = await uploader({ maxChunkSize: 2, persistentAcrossRestart: true, resumable: true }, (_, attempt) => {
    if (attempt === 1) return ack(1)
    throw error
  })
  await assert.rejects(run.upload(), e => e === error && !e.uploadCanResume)
  assert.equal(run.requests.length, 2)
  assert.deepEqual(run.cancelled, ['session'])
  assert.equal(run.storage.size, 0)
})

for (const outcome of ['rejected', 'uncertain', 'accepted']) {
  test(`upgrade polling preserves the request outcome: ${outcome}`, async t => {
    const cancelled = [], status = [], upgrades = [], warnings = []
    let poll, probeError, pending, probes = 0, now = 0, closed = 0
    const page = await mountComponent('views/box/systemManagement/systemMaintain/index.vue', {
      mocks: {
        './components/RunningDetail.vue': { default: { render: () => null } },
        'element-plus': {
          ElMessage: { error() {}, warning: text => warnings.push(text) }, ElMessageBox: { confirm: async () => {} },
          ElLoading: { service: () => ({ setText: text => status.push(text), close() { closed++ } }) }
        }
      },
      globals: {
        FormData, Date: class extends Date { static now() { return now } },
        sessionStorage: {
          getItem: () => pending,
          setItem(key, value) { pending = value },
          removeItem() { pending = null }
        },
        setTimeout(fn) { poll = fn; return 1 }, clearTimeout() { poll = null }
      },
      api: {
        queryModelAuthorization: async () => ({}),
        boxCheckUpgradeSpace: async () => ({ resData: { sufficient: true } }),
        boxCheckDeviceStatus: async () => {
          probes++
          if (probeError) throw probeError
          return { resData: { bootId: 'original' } }
        },
        getUploadCapabilities: async () => ({}),
        uploadAtomicModelTemp: async data => { assert.equal(data.get('purpose'), 'upgrade'); return ack(1, true) },
        boxSystemUpgrade: async ({ uploadId }) => {
          upgrades.push(uploadId)
          if (outcome === 'uncertain') throw new Error('offline')
          if (outcome === 'rejected') throw rejection()
          return { resCode: 1 }
        },
        cancelAtomicModelUpload: async ({ uploadId }) => cancelled.push(uploadId)
      }
    })
    t.after(page.unmount)
    const upload = page.all(n => n.type === 'el-upload' && n.props.accept === '.tar.gz')[0]
    upload.props['on-change']({ raw: new File(['sample'], 'cosmo-V1.0.0-0123456789abcdef0123456789abcdef.tar.gz') })
    const upgrade = () => page.all(n => n.type === 'el-button' && n.children.some(c => c.text === 'systemManage.upgrade'))[0]
    await upgrade().props.onClick()
    assert.deepEqual(upgrades, ['session'])
    assert.ok(status.includes('systemManage.fileTransferringProgress'))
    if (outcome === 'rejected') {
      assert.deepEqual(cancelled, ['session'])
      assert.equal(probes, 1)
      assert.equal(closed, 1)
      assert.ok(!poll)
      return
    }
    const accepted = outcome === 'accepted'
    assert.equal(status.at(-1), accepted ? 'systemManage.upgradeInProgress' : 'systemManage.upgradeOutcomeUncertain')
    for (const code of [200, 401, 503, 200]) {
      probeError = code === 200 ? null : { status: code }
      await poll()
      const confirmedStatus = code === 503 ? 'systemManage.deviceRestarting' : 'systemManage.waitingForDeviceRestart'
      assert.equal(status.at(-1), accepted ? confirmedStatus : 'systemManage.upgradeOutcomeUncertain')
    }
    now = 29999
    await poll()
    assert.equal(closed, 0)
    now = 30000
    await poll()
    await page.settle()
    assert.equal(closed, accepted ? 0 : 1)
    assert.equal(Boolean(pending), !accepted)
    if (!accepted) {
      assert.equal(upgrade().props.disabled, true)
      assert.ok(page.all(n => n.text === 'systemManage.upgradeBackgroundCheck').length)
      await upgrade().props.onClick()
      assert.deepEqual(upgrades, ['session'])
      await poll()
      assert.equal(closed, 1)
    }
    now = 15 * 60 * 1000
    await poll()
    await page.settle()
    assert.equal(probes, accepted ? 7 : 8)
    assert.equal(closed, 1)
    assert.ok(!upgrade().props.disabled)
    assert.ok(!pending)
    assert.ok(!poll)
    assert.deepEqual(warnings, [accepted ? 'systemManage.upgradeRecoveryTimeout' : 'systemManage.upgradeUnconfirmedTimeout'])
    assert.deepEqual(cancelled, [])
  })
}
