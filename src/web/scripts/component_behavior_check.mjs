import assert from 'node:assert/strict'
import { getCurrentInstance, h, reactive } from 'vue'
import { mountComponent } from './helpers/mount_behavior_component.mjs'

const parameter = await mountComponent('views/gam/countManagement/arrangeDetail/flow/ParameterSetting.vue', {
  props: { algorithmMetadata: { params: [{ key: 'threshold', name: 'Threshold', type: 'text', value: '1', level: '2' }] } }
})
try {
  const checkbox = () => parameter.all((n) => n.type === 'el-checkbox')[0]
  assert.ok(checkbox(), 'ownership checkbox must render')
  assert.equal(parameter.instance.saveParamConfig()[0].channelEditable, true, 'new parameters default editable')
  for (const checked of [false, true]) {
    checkbox().props.activate(checked)
    await parameter.settle()
    const [saved] = parameter.instance.saveParamConfig()
    assert.equal(saved.senior, checked ? 0 : 2)
    assert.equal(saved.channelEditable, checked)
  }
  parameter.all((n) => n.type === 'el-radio-group')[0].props.activate('detail')
  await parameter.settle()
  parameter.all((n) => n.type === 'button' && n.props.class === 'add-card')[0].props.onClick()
  await parameter.settle()
  const added = parameter.instance.saveParamConfig().at(-1)
  assert.equal(added.senior, 0, 'adding a parameter defaults to visible')
  assert.equal(added.channelEditable, true)
} finally { parameter.unmount() }

let resolveDevice
let requests = 0
const response = new Promise((resolve) => { resolveDevice = resolve })
const device = await mountComponent('views/box/systemManagement/systemConfig/components/DeviceInfo.vue', {
  api: { queryDeviceInfo: () => { requests++; return response } }
})
try {
  resolveDevice({ resData: { devInfoList: [
    { key: 'deviceType', name: 'Device', value: 'normal-device' },
    { key: 'rkllmAvailable', name: 'RKLLM', value: 'hidden-capability' },
    { key: 'futureExtension', name: 'Future', value: 'retained-extension' }
  ] } })
  await device.settle()
  const text = device.all(() => true).map((n) => n.text).join(' ')
  assert.ok(text.includes('normal-device'))
  assert.ok(text.includes('retained-extension'))
  assert.ok(!text.includes('hidden-capability'))
  assert.equal(requests, 1)
} finally { device.unmount() }

const emptyDevice = await mountComponent('views/box/systemManagement/systemConfig/components/DeviceInfo.vue', {
  api: { queryDeviceInfo: async () => ({ resData: {} }) }
})
try {
  await emptyDevice.settle()
  assert.equal(emptyDevice.all((n) => n.type === 'el-form-item').length, 0, 'missing device info renders an empty list')
} finally { emptyDevice.unmount() }

for (const platform of ['1', '-1', null, '15']) {
  for (const match of [true, false]) {
    const form = await mountComponent('views/gam/taskManager/editTask/dynamicForm.vue', {
      props: { modelValue: [
        { key: 'mode', type: 'switch', name: 'Mode', value: match ? '1' : '0', senior: 0 },
        { key: 'child', type: 'text', name: 'Child', value: 'kept-value', senior: 0, dependsOn: { key: 'mode', value: '1' } }
      ] },
      mocks: { './distanceDialog.vue': { default: { render: () => null } }, '@/assets/CatchPhoto.png': { default: '' }, echarts: { number: Number } },
      globals: { localStorage: { getItem: () => platform }, window: { localStorage: { getItem: () => platform } }, setTimeout: () => 1, clearTimeout: () => {} }
    })
    try {
      const childForms = form.all((n) => n.type === 'el-form' && n.props.model?.key === 'child')
      assert.equal(childForms.length, 1)
      assert.equal(childForms[0].props.disabled, !match)
      const data = form.instance.collect()
      assert.equal(data.find((p) => p.key === 'child')?.value, 'kept-value')
    } finally { form.unmount() }
  }
}

const dependent = await mountComponent('views/gam/taskManager/editTask/dynamicForm.vue', {
  props: { modelValue: [
    { key: 'mode', type: 'switch', value: '0', isColumn: true },
    { key: 'level', type: 'slider', value: '3', range: '2,8', isColumn: true, dependsOn: { key: 'mode', value: 1 } },
    { key: 'flags', type: 'check', options: [], value: [], isColumn: true, dependsOn: { key: 'mode', value: 1 } },
    { key: 'extra', type: 'text', value: 'hidden', isColumn: true, senior: 1, channelEditable: true }
  ] },
  mocks: { './distanceDialog.vue': { default: { render: () => null } } }
})
try {
  const child = () => dependent.all(n => n.type === 'el-form' && n.props.model?.key === 'level')[0]
  assert.equal(child().props.disabled, true)
  assert.equal(dependent.all(n => n.type === 'el-input').length, 0)
  dependent.all(n => n.type === 'el-switch')[0].props.activate('1')
  await dependent.settle()
  assert.equal(child().props.disabled, false)
  assert.equal(dependent.all(n => n.type === 'el-checkbox-group')[0].props.min, 1)
  const slider = dependent.all(n => n.type === 'el-slider')[0].props
  assert.deepEqual([slider.min, slider.max], [2, 8])
  slider.activate(6)
  dependent.instance.$.props.isHigher = true
  await dependent.settle()
  assert.equal(dependent.all(n => n.type === 'el-input')[0].props.modelValue, 'hidden')
  assert.equal(dependent.instance.collect().find(p => p.key === 'level').value, 6)
} finally { dependent.unmount() }

// Exercise the real SFC across parent echoes, external replacements and resets.
const formEvents = []
const editing = await mountComponent('views/gam/taskManager/editTask/dynamicForm.vue', {
  props: {
    modelValue: [
      { key: 'radio', type: 'radio', name: 'Radio', value: '1', senior: 0, isColumn: true, options: [{ name: 'One', value: '1' }, { name: 'Two', value: '2' }] },
      { key: 'name', type: 'text', name: 'Name', value: 'initial', senior: 0, isColumn: true, regexpr: '^.+$' },
      { key: 'scene', type: 'text', value: 'must-stay-owned', senior: 2, channelEditable: false }
    ],
    'onUpdate:modelValue': value => formEvents.push(value)
  },
  mocks: { './distanceDialog.vue': { default: { render: () => null } }, '@/assets/CatchPhoto.png': { default: '' } }
})
try {
  assert.equal(formEvents.length, 0, 'hydrating a form does not emit an edit')
  editing.all(n => n.type === 'el-radio-group')[0].props.activate('2')
  await editing.settle()
  assert.equal(formEvents.length, 1, 'a radio edit emits one model update')
  assert.equal(formEvents[0].find(p => p.key === 'radio').value, '2')
  editing.instance.$.props.modelValue = reactive(formEvents[0])
  await editing.settle()
  assert.equal(formEvents.length, 1, 'parent echo does not emit again')
  editing.instance.$.props.modelValue.find(p => p.key === 'name').value = 'reset-in-place'
  await editing.settle()
  assert.equal(editing.instance.collect().find(p => p.key === 'name').value, 'reset-in-place')
  editing.all(n => n.type === 'el-input')[0].props.activate('')
  assert.equal((await editing.instance.validateAndCollect()).valid, false)
  editing.all(n => n.type === 'el-input')[0].props.activate('saved-before-blur')
  const result = await editing.instance.validateAndCollect()
  assert.equal(result.valid, true)
  assert.equal(result.params.find(p => p.key === 'name').value, 'saved-before-blur')
  assert.ok(!result.params.some(p => p.key === 'scene'), 'scene-owned fields never enter the draft')
  editing.instance.$.props.modelValue = []
  await editing.settle()
  assert.equal(editing.instance.collect().length, 0, 'empty replacement clears the draft')
} finally { editing.unmount() }

const speakerCalls = []
const sound = await mountComponent('views/box/peripheralManagement/sound/index.vue', {
  mocks: { '@/components/TopBar.vue': { default: { render: () => null } }, moment: { default: null } },
  wrap: component => ({
    setup() {
      getCurrentInstance().appContext.app.component('el-table-column', {
        render() { return this.$slots.default?.({ row: { devId: 'speaker' }, $index: 0 }) }
      })
      return () => h(component)
    }
  }),
  api: {
    queryNetCard: async () => ({ resData: { netCardList: [] } }),
    queryAudioDevice: async () => ({ resData: { audioDevList: [], totalCount: 0 } }),
    queryAudioFile: async () => ({ resData: { audioFileList: [] } }),
    testAudioDevice: async params => { speakerCalls.push(JSON.parse(JSON.stringify(params))) }
  }
})
try {
  const testButtons = () => sound.all(n => n.type === 'el-button' && n.children.some(c => c.text === 'action.test'))
  testButtons()[0].props.onClick()
  await sound.settle()
  const controls = key => sound.all(n => n.type === 'el-form-item' && n.props.prop === key)
  for (const [key, min, max] of [['audioDevVolume', 1, 100], ['audioDevDuration', 60, 600],
    ['audioDevPlayCount', 1, 100], ['audioDevPlayInterval', 1, 60]]) {
    assert.equal(controls(key).length, 2)
    for (const field of controls(key)) {
      const pattern = field.props.rules[1].pattern
      assert.deepEqual([min - 1, min, max, max + 1].map(n => pattern.test(String(n))), [false, true, true, false])
    }
  }
  const [audio, speech] = controls('audioDevVolume').map(n => sound.all(c => c.type === 'el-input', n)[0])
  audio.props.activate('72')
  await sound.settle()
  assert.equal(speech.props.modelValue, '50')
  testButtons()[1].props.onClick()
  sound.all(n => n.type === 'el-tabs')[0].props['onUpdate:modelValue']('second')
  await sound.settle()
  testButtons()[1].props.onClick()
  assert.deepEqual(speakerCalls, [
    { operation: 1, devSn: 'speaker', data: '', volume: 72, duration: 60, times: 1, gap: 1 },
    { operation: 2, devSn: 'speaker', data: '', volume: 50, duration: 60, times: 1, gap: 1, speed: 50, tone: 0 }
  ])
} finally { sound.unmount() }

const parentConfig = reactive({
  channelId: 'channel-parent',
  taskParam: [{ key: 'name', type: 'text', name: 'Name', value: 'initial', senior: 0, isColumn: true }]
})
const parameterPanel = await mountComponent('views/gam/taskManager/editTask/paramSetting.vue', {
  props: { config: parentConfig, algorithmCode: 'algorithm-parent' },
  mocks: { './distanceDialog.vue': { default: { render: () => null } }, '@/assets/CatchPhoto.png': { default: '' } },
  globals: { document: { addEventListener() {}, removeEventListener() {} } }
})
try {
  const input = () => parameterPanel.all(n => n.type === 'el-input')[0]
  input().props.activate('through-parent')
  await parameterPanel.settle()
  assert.equal(parentConfig.taskParam[0].value, 'through-parent', 'real parent v-model receives the edit')
  parentConfig.taskParam[0].value = 'parent-reset'
  await parameterPanel.settle()
  assert.equal(input().props.modelValue, 'parent-reset', 'real parent in-place reset reaches the child draft')
  assert.equal((await parameterPanel.instance.validateAndCollect()).params[0].value, 'parent-reset')
} finally { parameterPanel.unmount() }

let resolveLibrary
const library = await mountComponent('views/gam/taskManager/editTask/dynamicForm.vue', {
  props: { modelValue: [{ key: 'library', type: 'commoditySet', name: 'Library', value: '', senior: 0, isColumn: true }] },
  mocks: { './distanceDialog.vue': { default: { render: () => null } }, '@/assets/CatchPhoto.png': { default: '' } },
  api: { queryThingsLibInfo: () => new Promise(resolve => { resolveLibrary = resolve }) }
})
try {
  library.instance.$.props.modelValue = [{ key: 'new', type: 'text', name: 'New', value: 'new-model', senior: 0, isColumn: true }]
  library.instance.$.props.algorithmCode = 'changed'
  await library.settle()
  resolveLibrary({ resData: { thingsLibList: [{ id: 'old-id', name: 'Old' }] } })
  await library.settle()
  assert.deepEqual(JSON.parse(JSON.stringify(library.instance.collect().map(p => [p.key, p.value]))), [['new', 'new-model']], 'late library reply cannot modify a new model')
} finally { library.unmount() }

for (const platform of ['1', '-1', null, '15']) for (const scenario of [
  { search: '?channelId=outer', hash: '#/edit?channelId=hash-channel', expected: 'hash-channel' },
  { search: '?channelCode=legacy', hash: '#/edit', expected: 'resolved-channel', legacy: true },
  { search: '', hash: '#/edit', expected: 'prop-channel' }
]) {
  const calls = []
  const storage = { getItem: key => key === 'platformType' ? platform : null }
  const service = await mountComponent('views/gam/taskManager/editTask/serviceConfig.vue', {
    props: { channelId: 'prop-channel' },
    mocks: {
      './areaSetting2.vue': { default: { render: () => null } }, './paramSetting.vue': { default: { render: () => null } },
      './BatchApplication.vue': { default: { render: () => null } }, '@/components/eventBus.js': { default: { $emit() {} } }, uuid: { v4: () => 'fixture-id' }
    },
    globals: { localStorage: storage, window: { location: scenario, localStorage: storage } },
    api: {
      algorithmInquire: async () => ({ resData: { rows: [] } }),
      selectConfigByAlgorithmId: () => new Promise(() => {}),
      selectAllAlgorithmInfo: async (params) => { calls.push(params); return { resData: {} } },
      channelCodeDetail: async (params) => { assert.equal(params.channelCode, 'legacy'); return { resData: { channelId: 'resolved-channel' } } },
      queryTimeTemplatePage: async () => ({ resData: { rows: [] } })
    }
  })
  try {
    await service.settle()
    assert.equal(calls.length, 1, 'one channel lookup per mount')
    assert.equal(calls[0].channelId, scenario.expected)
  } finally { service.unmount() }
}

// Save through the real service -> parameter panel -> dynamic form chain.
for (const scenario of [
  { enabled: '0', inactive: 'kept', valid: true },
  { enabled: '0', inactive: '', valid: false },
  { enabled: '0', inactive: 'kept', leads: '', valid: true },
  { enabled: '1', inactive: 'kept', leads: '', valid: false },
  { enabled: '1', inactive: 'kept', leads: 'legacy', valid: true }
]) {
  const saved = [], errors = []
  const taskParams = [
    { key: 'mode', type: 'switch', value: '0' },
    { key: 'inactive', type: 'text', value: scenario.inactive, regexpr: '^.+$', dependsOn: { key: 'mode', value: '1' } },
    { key: 'unrelated', type: 'switch', value: '1' },
    { key: 'isEnabled', type: 'switch', value: scenario.enabled },
    { key: 'sceneOnly', type: 'text', value: '', regexpr: '^.+$', senior: 2, channelEditable: false },
    { key: 'cycleA', type: 'switch', value: '1', dependsOn: { key: 'cycleB', value: '1' } },
    { key: 'cycleB', type: 'switch', value: '1', dependsOn: { key: 'cycleA', value: '1' } },
    ...('leads' in scenario ? [{ key: 'LeadsRadio', type: 'text', value: scenario.leads, regexpr: '^.+$' }] : [])
  ].map(param => ({ name: param.key, senior: 0, isColumn: true, ...param }))
  const storage = { getItem: () => null }
  const service = await mountComponent('views/gam/taskManager/editTask/serviceConfig.vue', {
    props: { channelId: 'channel-submission', joinType: 0 },
    mocks: {
      './areaSetting2.vue': { default: { render() { return h({ methods: { submit: () => [] }, render: () => null }, { ref: 'canvasRef' }) } } },
      './BatchApplication.vue': { default: { render: () => null } },
      './distanceDialog.vue': { default: { render: () => null } },
      '@/assets/CatchPhoto.png': { default: '' },
      '@/components/eventBus.js': { default: { $emit() {} } },
      uuid: { v4: () => 'fixture-id' }
    },
    globals: {
      localStorage: storage, window: { location: { search: '', hash: '' }, localStorage: storage },
      document: { addEventListener() {}, removeEventListener() {} },
      setTimeout: () => 1, clearTimeout() {}
    },
    message: { error: value => errors.push(value) },
    api: {
      algorithmInquire: async () => ({ resData: { rows: [{ algorithmId: 'algorithm-submission', algorithmCode: '2001', algorithmCategory: '2', algorithmName: 'Submission' }] } }),
      selectAllAlgorithmInfo: async () => ({ resData: { algorithmIds: ['algorithm-submission'] } }),
      queryTimeTemplatePage: async () => ({ resData: { rows: [] } }),
      selectConfigByAlgorithmId: async () => ({ resData: {
        category: 0, taskEnableStatus: 0,
        algorithmMetadata: JSON.stringify({ regionType: 'polygon', scheduleSupport: 0, params: taskParams }),
        taskConfig: { areas: [], shieldedAreas: [], params: [] }
      } }),
      saveOrUpdate: async data => { saved.push(JSON.parse(JSON.stringify(data))); return { resCode: 1 } }
    }
  })
  try {
    for (let i = 0; i < 6; i++) await service.settle()
    service.all(node => node.props.id === 'onboarding-save-service')[0].props.onClick()
    for (let i = 0; i < 6; i++) await service.settle()
    assert.equal(saved.length, scenario.valid ? 1 : 0, JSON.stringify(scenario))
    assert.equal(errors.length, scenario.valid ? 0 : 1)
    if (scenario.valid) {
      assert.equal(saved[0].channelId, 'channel-submission')
      assert.equal(saved[0].algorithmId, 'algorithm-submission')
      assert.deepEqual(saved[0].taskConfig.params, [
        { key: 'mode', value: '0' },
        { key: 'inactive', value: 'kept' },
        { key: 'unrelated', value: '1' },
        { key: 'isEnabled', value: scenario.enabled },
        ...(scenario.enabled === '1' ? [{ key: 'LeadsRadio', value: scenario.leads }] : []),
        { key: 'param.privacyEnabled', value: '0' },
        { key: 'param.privacyLabels', value: '*' },
        { key: 'param.privacyStrength', value: '2' }
      ])
    }
  } finally { service.unmount() }
}

console.log('Component behavior checks passed')

await import('./edge_behavior_check.mjs')
await import('./batch_region_preservation_check.mjs')
await import('./shielded_region.test.mjs')

await import('./realtime_preview_behavior_check.mjs')

await import('./scene_task_display_check.mjs')
await import('./linkage_strategy_behavior_check.mjs')
await import('./picture_library_selection_check.mjs')
await import('./library_deletion_check.mjs')
await import('./picture_match_node_check.mjs')

await import('./image_analysis_library_check.mjs')

await import('./scene_source_filter_check.mjs')

await import('./picture_pair_check.mjs')
