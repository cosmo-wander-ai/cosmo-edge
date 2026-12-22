import assert from 'node:assert/strict'
import { readFile } from 'node:fs/promises'
import { test } from 'node:test'
import vm from 'node:vm'
import * as vue from 'vue'
import { parse, compileScript } from '@vue/compiler-sfc'
import { mountComponent } from './helpers/mount_behavior_component.mjs'

const filename = new URL('../src/views/gam/taskManager/components/Gb28181Dialog.vue', import.meta.url)
const { descriptor, errors } = parse(await readFile(filename, 'utf8'), { filename: filename.pathname })
assert.deepEqual(errors, [])
const script = compileScript(descriptor, { id: 'gb-test' })
const access = await readFile(new URL('../src/views/gam/taskManager/components/gb28181Access.js', import.meta.url), 'utf8')
const device = { id: '34020000001110000001', username: 'auth-account', hasPassword: true, online: true, state: 'registered', channels: [{ id: '34020000001320000001', name: 'Entrance', added: false, state: 'idle', error: '' }] }
const config = { enabled: true, listening: true, platformId: '34020000002000000001', realm: '3402000000', address: '', sipPort: 5060, heartbeatTimeout: 180, devices: [device] }

async function dialog(handler = () => config, network = async () => ({ resData: { netCardList: [] } })) {
  const calls = [], events = [], timers = [], networkCalls = []
  const context = vm.createContext({ console, window: { location: { hostname: '192.0.2.10' } }, setInterval: fn => { timers.push(fn); return timers.length }, clearInterval() {} })
  const mocks = {
    vue, '@/i18n': { t: (key, values) => values ? `${key}:${values.code}` : key },
    'element-plus': { ElMessageBox: { confirm: async () => {} } },
    '@/utils/request': { request: async request => {
      if (request.url === '/gtw/cwai/network/QueryNetCard') { networkCalls.push(request); return network() }
      calls.push(request.data); return { resData: { success: true, ...await handler(request.data) } }
    } }
  }
  const cache = new Map()
  const linker = async specifier => {
    if (cache.has(specifier)) return cache.get(specifier)
    if (specifier === './gb28181Access.js') {
      const module = new vm.SourceTextModule(access, { context }); cache.set(specifier, module); await module.link(linker); return module
    }
    const values = mocks[specifier]; assert.ok(values, specifier)
    const module = new vm.SyntheticModule(Object.keys(values), function () { for (const [name, value] of Object.entries(values)) this.setExport(name, value) }, { context })
    cache.set(specifier, module); return module
  }
  const module = new vm.SourceTextModule(script.content, { context }); await module.link(linker); await module.evaluate()
  const scope = vue.effectScope()
  const state = scope.run(() => module.namespace.default.setup({}, { expose() {}, emit: event => events.push(event) }))
  return { state, calls, events, timers, networkCalls, stop: () => scope.stop() }
}

const networkFixture = async () => ({ resData: { netCardList: [
  { ipAddr: '192.0.2.10', ethName: 'eth0' }, { ipAddr: '192.0.2.10', ethName: 'eth1' },
  { ipAddr: '192.0.2.11', ethName: 'eth2' }, { ipAddr: '0.0.0.0' }, { ipAddr: '127.0.0.1' },
  { ipAddr: '224.0.0.1' }, { ipAddr: '256.1.1.1' }, { ipAddr: '::1' }, { ipAddr: '' }
] } })
test('GB automatic addressing stays automatic and offers only actual usable interfaces', async () => {
  const d = await dialog(undefined, networkFixture); await d.state.open()
  assert.equal(d.state.platform.address, ''); assert.equal(d.state.addressChoice.value, 'auto')
  assert.equal(d.state.addresses.value.length, 2)
  assert.equal(d.state.addresses.value[0].name, 'eth0 / eth1')
  assert.match(d.state.addressLabel(d.state.addresses.value[0]), /gbAccess.loginAddress/)
  assert.doesNotMatch(d.state.addressLabel(d.state.addresses.value[1]), /gbAccess.loginAddress/)
  assert.equal(d.networkCalls[0].method, 'get')
  d.state.addressChoice.value = '192.0.2.11'; d.state.chooseAddress('192.0.2.11')
  await d.state.refresh(); assert.equal(d.state.platform.address, '192.0.2.11')
  await d.state.savePlatform()
  const save = d.calls.find(c => c.action === 'savePlatform')
  assert.equal(save.address, '192.0.2.11'); assert.equal(Object.hasOwn(save, 'addressChoice'), false)
  d.state.addressChoice.value = 'auto'; d.state.chooseAddress('auto'); await d.state.savePlatform()
  assert.equal(d.calls.filter(c => c.action === 'savePlatform').at(-1).address, '')
  d.state.close(); d.stop()
})
test('selecting the automatic platform address saves an empty address', async t => {
  const saves = []
  const view = await mountComponent('views/gam/taskManager/components/Gb28181Dialog.vue', {
    globals: { window: { location: { hostname: '192.0.2.10' } } },
    mocks: {
      'element-plus': { ElMessageBox: {} },
      '@/utils/request': { request: async ({ url, data }) => {
        if (url.endsWith('/QueryNetCard')) return networkFixture()
        if (data.action === 'savePlatform') saves.push(data.address)
        return { resData: { ...config, success: true, listening: false, devices: [], address: '192.0.2.11' } }
      } }
    },
    wrap: component => ({ ...component, components: { ElTable: { render: () => null } } })
  })
  t.after(view.unmount)
  await view.instance.open()
  await view.settle()
  const [select] = view.all(n => n.type === 'el-select' && n.props.modelValue === '192.0.2.11')
  assert.ok(select, 'The address selector must show the configured interface')
  const [automatic] = view.all(n => n.type === 'el-option' && n.props.label === 'gbAccess.autoAddress', select)
  assert.ok(automatic, 'The address selector must offer automatic addressing')
  assert.equal(automatic.props.value, 'auto')
  select.props.activate(automatic.props.value)
  await view.settle()
  const [save] = view.all(n => n.type === 'el-button' && n.children.some(c => c.text === 'action.save'))
  await save.props.onClick()
  assert.deepEqual(saves, [''])
})
test('GB preserves existing custom addresses and supports explicit automatic reset', async () => {
  const d = await dialog(() => ({ ...config, address: '198.51.100.8' }), networkFixture); await d.state.open()
  assert.equal(d.state.addressChoice.value, 'manual'); assert.equal(d.state.addressAdvanced.value[0], 'address')
  await d.state.savePlatform(); assert.equal(d.calls.find(c => c.action === 'savePlatform').address, '198.51.100.8')
  d.state.enableManualAddress(false); await d.state.savePlatform()
  assert.equal(d.calls.filter(c => c.action === 'savePlatform').at(-1).address, '')
  d.state.close(); d.stop()
})
test('GB interface failures do not overwrite saved settings or block valid saves', async () => {
  const d = await dialog(() => ({ ...config, address: '192.0.2.10' }), async () => { throw new Error('offline') }); await d.state.open()
  assert.equal(d.state.ready.value, true); assert.equal(d.state.addressWarning.value, 'gbAccess.addressLoadFailed')
  assert.equal(d.state.addresses.value.length, 0); assert.equal(d.state.platform.address, '192.0.2.10')
  await d.state.savePlatform(); assert.equal(d.calls.find(c => c.action === 'savePlatform').address, '192.0.2.10')
  d.state.close(); d.stop()
})
test('GB manual addresses require one usable IPv4 address', async () => {
  const d = await dialog(); await d.state.open(); d.state.enableManualAddress(true)
  for (const value of ['', '127.0.0.1', '0.0.0.0', '224.1.1.1', '255.255.255.255', '01.2.3.4', 'host.local', '192.0.2.10:5060', '192.0.2.10,192.0.2.11']) {
    d.state.platform.address = value; await d.state.savePlatform(); assert.equal(d.state.message.value, 'gbAccess.invalidAddress')
  }
  assert.equal(d.calls.length, 1)
  d.state.platform.address = '192.0.2.10'; await d.state.savePlatform()
  assert.equal(d.calls.find(c => c.action === 'savePlatform').address, '192.0.2.10')
  d.state.close(); d.stop()
})
test('GB page loads configuration and does not authenticate devices during list refresh', async () => {
  const d = await dialog(); await d.state.open()
  assert.equal(d.state.ready.value, true); assert.equal(d.state.deviceForm.password, '')
  assert.deepEqual(d.calls.map(c => c.action), ['list']); assert.equal(d.state.tab.value, 'devices')
  d.state.close(); d.stop()
})
test('GB disabled platform opens settings and unavailable load blocks writes', async () => {
  let d = await dialog(() => ({ ...config, listening: false, enabled: false })); await d.state.open()
  assert.equal(d.state.tab.value, 'platform'); d.state.close(); d.stop()
  d = await dialog(() => { throw new Error('service_unavailable') }); await d.state.open(); await d.state.savePlatform()
  assert.equal(d.state.ready.value, false); assert.equal(d.calls.length, 1); d.state.close(); d.stop()
})
test('GB new devices require an explicit SIP password; saves clear credentials', async () => {
  const d = await dialog(); await d.state.open(); d.state.deviceForm.id = device.id
  await d.state.saveDevice(); assert.equal(d.calls.length, 1); assert.equal(d.state.message.value, 'gbAccess.passwordRequired')
  d.state.deviceForm.password = 'fixture-password'; await d.state.saveDevice()
  const save = d.calls.find(c => c.action === 'saveDevice')
  assert.equal(save.username, device.id); assert.equal(save.allowUnauthenticated, false)
  assert.equal(d.state.deviceForm.password, ''); d.state.close(); d.stop()
})
test('GB editing preserves omitted password and supports a different authentication ID', async () => {
  const d = await dialog(); await d.state.open(); d.state.editDevice(device); await d.state.saveDevice()
  const save = d.calls.find(c => c.action === 'saveDevice')
  assert.equal(save.username, 'auth-account'); assert.equal(Object.hasOwn(save, 'password'), false)
  d.state.close(); d.stop()
})
test('GB media transport defaults to TCP, preserves UDP edits and clears on reset', async () => {
  const d = await dialog(); await d.state.open()
  assert.equal(d.state.deviceForm.mediaTransport, 'tcp')
  d.state.editDevice({ ...device, mediaTransport: 'udp' }); await d.state.saveDevice()
  assert.equal(d.calls.find(c => c.action === 'saveDevice').mediaTransport, 'udp')
  assert.equal(d.state.deviceForm.mediaTransport, 'tcp')
  d.state.editDevice(device); await d.state.saveDevice()
  assert.equal(d.calls.filter(c => c.action === 'saveDevice').at(-1).mediaTransport, 'tcp')
  d.state.close(); d.stop()
})
test('GB catalog refresh preserves edited names and adds the channel ID not the device ID', async () => {
  const d = await dialog(); await d.state.open()
  d.state.devices.value[0].channels[0].channelName = 'Custom name'; await d.state.refresh()
  const row = d.state.devices.value[0], channel = row.channels[0]
  assert.equal(channel.channelName, 'Custom name')
  await d.state.addChannel(row, channel)
  const save = d.calls.find(c => c.action === 'addChannel')
  assert.equal(save.deviceId, device.id); assert.equal(save.channelId, device.channels[0].id); assert.equal(save.channelName, 'Custom name')
  assert.deepEqual(d.events, ['saved']); d.state.close(); d.stop()
})
test('GB compatibility mode is explicit and closing clears unfinished credentials', async () => {
  const d = await dialog(); await d.state.open(); Object.assign(d.state.deviceForm, { id: device.id, allowUnauthenticated: true })
  await d.state.saveDevice(); assert.equal(d.calls.find(c => c.action === 'saveDevice').allowUnauthenticated, true)
  d.state.deviceForm.password = 'unsaved'; d.state.close(); assert.equal(d.state.deviceForm.password, ''); d.stop()
})


test('GB device expansion is explicit, survives polling, and resets on reopen', async () => {
  const d = await dialog(); await d.state.open()
  assert.deepEqual(Array.from(d.state.expandedDevices.value), [])
  const row = d.state.devices.value[0]
  d.state.rememberExpanded(row, [row])
  await d.state.refresh()
  assert.deepEqual(Array.from(d.state.expandedDevices.value), [device.id])
  assert.notEqual(d.state.devices.value[0], row)
  d.state.rememberExpanded(d.state.devices.value[0], [])
  await d.state.refresh()
  assert.deepEqual(Array.from(d.state.expandedDevices.value), [])
  d.state.rememberExpanded(d.state.devices.value[0], [d.state.devices.value[0]])
  d.state.close(); await d.state.open()
  assert.deepEqual(Array.from(d.state.expandedDevices.value), [])
  assert.ok(d.calls.every(call => call.action === 'list'))
  d.state.close(); d.stop()
})

test('GB device editor opens on demand and cancels without saving credentials', async () => {
  const d = await dialog(); await d.state.open()
  assert.equal(d.state.deviceEditorVisible.value, false)
  d.state.startDevice()
  assert.equal(d.state.deviceEditorVisible.value, true)
  assert.equal(d.state.editing.value, false)
  d.state.deviceForm.password = 'unsaved-fixture-password'
  d.state.deviceAdvanced.value = ['advanced']
  d.state.resetDevice()
  assert.equal(d.state.deviceEditorVisible.value, false)
  assert.equal(d.state.deviceForm.password, '')
  assert.deepEqual(Array.from(d.state.deviceAdvanced.value), [])
  d.state.editDevice({ ...device, allowUnauthenticated: true })
  assert.equal(d.state.deviceEditorVisible.value, true)
  assert.equal(d.state.editing.value, true)
  assert.deepEqual(Array.from(d.state.deviceAdvanced.value), ['advanced'])
  assert.equal(d.state.deviceForm.id, device.id)
  d.state.resetDevice()
  assert.equal(d.state.deviceForm.id, '')
  assert.deepEqual(d.calls.map(call => call.action), ['list'])
  d.state.close(); d.stop()
})
