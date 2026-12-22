import assert from 'node:assert/strict'
import { loadBehaviorModule } from './helpers/load_behavior_module.mjs'

const calls = []
const result = Promise.resolve({ resCode: 1 })
const { default: api } = await loadBehaviorModule('api/index.js', {
  mocks: { '@/utils/request': { request: config => { calls.push(config); return result } } }
})

const cases = [
  ['dologin', '/gtw/cwai/login/dologin'],
  ['algorithmInquire', '/gtw/cwai/algorithm/page'],
  ['getChannelList', '/gtw/cwai/camera/page'],
  ['queryDocumentUrl', '/gtw/cwai/System/QueryDocumentUrl'],
  ['uploadAtomicModelTemp', '/gtw/cwai/atomic/model/uploadTemp'],
  ['cancelAtomicModelUpload', '/gtw/cwai/atomic/model/cancelUpload', { silentError: true }],
  ['boxAlgorithmUpload', '/gtw/cwai/algorithm/Upload'],
  ['boxSwitchTask', '/gtw/cwai/Task/SwitchTask'],
  ['boxDeleteTask', '/gtw/cwai/task/delete'],
  ['boxDeleteEvent', '/gtw/cwai/event/delete', { silentError: true }],
  ['queryLocalAudioOut', '/gtw/cwai/Audio/QueryLocalAudioOut', { silentError: true }],
  ['setLocalAudioOut', '/gtw/cwai/Audio/SetLocalAudioOut', { silentError: true }],
  ['queryTimeTemplatePage', '/gtw/cwai/schedule/Page'],
  ['boxRecaptureImage', '/gtw/cwai/Camera/GetPicture'],
  ['queryThingsLibInfo', '/gtw/cwai/ThingsLibrary/QueryThingsLibInfo'],
  ['queryPersonLibInfo', '/gtw/cwai/BodyLibrary/QueryPersonLibInfo'],
  ['queryFaceLibInfo', '/gtw/cwai/Library/QueryFaceLibInfo'],
  ['boxUpdateAlgorithmLayout', '/gtw/cwai/algorithm/update'],
  ['boxDeleteAlgorithmLayout', '/gtw/cwai/algorithm/delete'],
  ['installModelAuthorization', '/gtw/cwai/System/InstallModelAuthorization'],
  ['pTaskCreate', '/gtw/cwai/aihost/PTaskCreate', { timeout: 120000 }]
]
for (const [name, url, options = {}] of cases) {
  const data = { id: 0, name: '测试 "quoted"', values: [] }
  assert.equal(api[name](data), result, `${name} must return the request promise`)
  const config = calls.pop()
  assert.equal(config.data, data, `${name} must forward the original payload`)
  assert.deepEqual(JSON.parse(JSON.stringify(config)), { url, method: 'post', data, ...options })
}
assert.equal(api.getUploadCapabilities(), result)
assert.deepEqual(JSON.parse(JSON.stringify(calls.pop())), {
  url: '/gtw/cwai/atomic/model/uploadCapabilities', method: 'post', data: {}, silentError: true
})
assert.equal(api.logout(), result)
assert.deepEqual(JSON.parse(JSON.stringify(calls.pop())), {
  url: '/gtw/cwai/login/Logout', method: 'post', data: {}, timeout: 5000,
  silentError: true, suppressAuthRedirect: true
})
assert.equal(api.exportAlgorithmLayout(), '/gtw/cwai/algorithm/layout/export')
assert.equal(api.queryModelAuthorization(), result)
assert.deepEqual(JSON.parse(JSON.stringify(calls.pop())), {
  url: '/gtw/cwai/System/QueryModelAuthorization', method: 'post', data: {}
})
assert.equal(api.exportSingleAlg(), '/gtw/cwai/algorithm/layout/exportSingleAlg')
assert.equal(api.exportModelConfig(), '/gtw/cwai/atomic/model/exportConfig')
assert.equal(calls.length, 0, 'URL helpers must not send a request')
console.log('API contract checks passed (merged exports, payloads, options and URL helpers)')
