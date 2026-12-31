import assert from 'node:assert/strict'
import moment from 'moment'
import { h } from 'vue'
import { mountComponent } from './helpers/mount_behavior_component.mjs'

const route = { query: { channel: 'file' } }
const edits = []
const changes = []
let enabled = 0
let timer
const view = await mountComponent('views/box/videoAccess/VideoDiagnostics.vue', {
  wrap: Panel => ({
    // The in-memory renderer has no Element Plus table to provide a scoped row.
    beforeCreate() { this.$.appContext.app.component('el-table-column', { render: () => null }) },
    render: () => h(Panel)
  }),
  mocks: {
    'vue-router': { useRoute: () => route, useRouter: () => ({ replace: ({ query }) => { route.query = query } }) },
    moment: { default: moment }
  },
  globals: {
    setTimeout(fn) { timer = fn; return 1 },
    clearTimeout() { timer = undefined }
  },
  api: {
    queryTimeTemplatePage: async () => ({ resData: { rows: [{ scheduleId: 'day', scheduleName: 'all' }] } }),
    getChannelList: async () => ({ resData: { rows: [
      { videoChannelId: 'live', channelType: 0, channelName: 'live video' },
      { videoChannelId: 'file', channelType: 3, channelName: 'file video' }
    ] } }),
    selectConfigByAlgorithmId: async ({channelId}) => ({ resData: {
      taskEnableStatus: channelId === 'file' ? enabled : 0,
      taskConfig: { params: [{ key: 'param.healthMaskTop', value: '12' }, { key: 'other', value: '42' },
        ...(channelId === 'file' ? [{ key: 'param.healthReference', value: '1' }] : [])] }
    } }),
    saveOrUpdate: async request => { edits.push(request); enabled = 1 },
    boxSwitchTask: async request => { changes.push(request); enabled = 0 },
    queryRunningDetail: async ({tasks}) => ({ resData: { status: [{
      channelId: tasks[0].split('_')[0], algorithmId: '980010',
      actionStatus: [{ videoHealth: { stream: 'progressing', picture: 'black', referenceState: 'ready', detailRatio: 0.57, samples: 5, transitions: 3 } }]
    }] } }),
    boxQueryEvent: async query => {
      assert.deepEqual([...query.algorithmCodes], ['980010'])
      return { resData: { rows: [{ id: query.videoChannelId, property: JSON.stringify({
        videoHealth: { phase: 'recovered', reason: 'black', durationMs: 7010 }
      }) }, { property: 'malformed' }] } }
    }
  }
})
const flush = async () => { for (let i = 0; i < 6; i++) await view.settle() }
const controls = type => view.all(n => n.type === type)
const click = async name => {
  const button = controls('el-button').find(n => [n, ...n.children].some(child => child.text.trim() === 'videoHealth.' + name))
  assert.ok(button, name)
  await button.props.onClick()
  await flush()
}

try {
  await flush()
  const records = () => controls('el-table')[0].props.data
  assert.equal(records().length, 1)
  assert.equal(records()[0].id, 'file')
  assert.equal(records()[0].event.phase, 'recovered')
  await click('replay')
  assert.equal(edits[0].channelId, 'file')
  assert.equal(edits[0].scheduleId, 'day')
  const params = Object.fromEntries(edits[0].taskConfig.params.map(p => [p.key, p.value]))
  assert.equal(params['param.healthMaskTop'], '12')
  assert.equal(params['param.videoRepeatCount'], '1')
  assert.equal(params.other, '42')
  assert.equal(params['param.healthReference'], '1')
  assert.ok(view.all(n => n.text === '57%').length)
  assert.ok(timer)
  assert.ok(view.all(n => n.text === 'videoHealth.black').length)
  await click('stop')
  assert.equal(changes[0].switch, 0)
  assert.equal(timer, undefined)
  controls('el-select')[0].props.activate('live')
  await flush()
  assert.equal(records()[0].id, 'live')
  await click('start')
  assert.equal(edits[1].channelId, 'live')
  assert.equal(edits[1].taskConfig.params.find(p => p.key === 'param.healthReference').value, '0')
  assert.ok(!edits[1].taskConfig.params.some(p => p.key === 'param.videoRepeatCount'))
} finally {
  view.unmount()
}
assert.equal(timer, undefined)
