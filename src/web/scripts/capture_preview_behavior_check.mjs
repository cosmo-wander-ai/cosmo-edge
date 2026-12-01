import assert from 'node:assert/strict'
import * as Vue from 'vue'
import { mountComponent } from './helpers/mount_behavior_component.mjs'

const plain = value => JSON.parse(JSON.stringify(value))
const text = node => [node.text, ...node.children.map(text)].join(' ')
const hasClass = (node, name) => String(node.props.class || '').split(/\s+/).includes(name)
const channel = { videoChannelId: 'existing-channel', channelName: 'Existing test channel', channelStatus: 1, channelType: 0 }

// The real gallery pages, capture dialog, rectangle and player run against
// controlled Element Plus rendering, canvas drawing context, APIs and transport.
const Tree = {
  inheritAttrs: false,
  props: ['data'],
  methods: { filter() {}, setCurrentKey() {} },
  render() {
    const rows = list => list.flatMap(data => [
      ...(this.$slots.default?.({ node: { label: data.label }, data }) || []),
      ...rows(data.children || [])
    ])
    return Vue.h('fixture-tree', this.$attrs, rows(this.data || []))
  }
}
const Transition = { inheritAttrs: false, setup: (_, { slots }) => () => slots.default?.() }

for (const library of ['workClothes', 'item']) {
  for (const protocol of ['httpflv', 'webrtc']) {
    const isItem = library === 'item'
    const libraryId = isItem ? 42 : 'existing-library'
    const fields = isItem ? 'things' : 'person'
    const apiKind = isItem ? 'Things' : 'Person'
    const appearance = Vue.shallowRef({ preference: 'light', resolved: 'light' })
    const timers = new Map()
    const transports = []
    const calls = { cameraList: [], request: [], stop: [], heartbeat: [], capture: [], save: [], refresh: [] }
    const captureResponses = []
    const errors = []
    const warnings = []
    let timerId = 0
    const schedule = (callback, delay, repeat) => {
      const id = ++timerId
      timers.set(id, { callback, delay, repeat })
      return id
    }
    const runTimeouts = delay => {
      const pending = [...timers].filter(([, timer]) => !timer.repeat && timer.delay === delay)
      assert.ok(pending.length, `expected a scheduled ${delay}ms callback`)
      for (const [id, timer] of pending) { timers.delete(id); timer.callback() }
    }
    const document = {
      hidden: false, onvisibilitychange: null, onmouseup: null,
      documentElement: { dataset: { theme: 'light' } },
      getElementById(id) {
        const canvas = view.all(node => node.type === 'canvas' && node.props.id === id)[0]
        assert.ok(canvas)
        Object.assign(canvas, { width: canvas.props.width, height: canvas.props.height })
        return canvas
      }
    }
    const window = { location: { hostname: 'fixture.invalid', protocol: 'http:' }, RTCPeerConnection: class {} }
    const flv = {
      isSupported: () => true,
      Events: { ERROR: 'error', SCRIPTDATA_ARRIVED: 'metadata' },
      createPlayer(options) {
        assert.equal(protocol, 'httpflv')
        assert.match(options.url, /^http:\/\/fixture\.invalid:8080\//)
        const listeners = new Map()
        const events = new Map()
        const player = Vue.markRaw({
          kind: 'httpflv', starts: 0, stops: 0, unloaded: 0, detached: 0, destroyed: 0, video: null,
          attachMediaElement(element) {
            this.video = Vue.toRaw(element)
            element.buffered = { length: 0 }
            element.addEventListener = (name, callback) => listeners.set(name, callback)
            element.removeEventListener = (name, callback) => {
              if (listeners.get(name) === callback) listeners.delete(name)
            }
          },
          load() { listeners.get('canplay')?.() },
          play() { this.starts++ },
          pause() { this.stops++ },
          unload() { this.unloaded++ },
          detachMediaElement() { this.detached++ },
          destroy() { this.destroyed++ },
          on(name, callback) { events.set(name, callback) },
          off(name) { events.delete(name) },
          emit(name) { events.get(name)?.() }
        })
        transports.push(player)
        return player
      }
    }
    const mocks = {
      vue: { ...Vue, Transition },
      '@element-plus/icons-vue': Object.fromEntries(['DArrowRight', 'Search', 'Close', 'CopyDocument', 'FullScreen', 'Plus', 'EditPen', 'Delete', 'QuestionFilled'].map(name => [name, name])),
      './components/infoCreate.vue': { default: { render: () => null } },
      '@/components/TopBar.vue': { default: { render: () => null } },
      'flv.js': { default: flv },
      '@/utils/whepPlayer': {
        createWhepPlayer(options) {
          assert.equal(protocol, 'webrtc')
          assert.match(options.url, /^http:\/\/fixture\.invalid:1985\//)
          const player = Vue.markRaw({
            kind: 'webrtc', starts: 0, stops: 0, video: Vue.toRaw(options.video),
            start() { this.starts++; options.onConnected() },
            stop() { this.stops++ }
          })
          transports.push(player)
          return player
        }
      },
      '@/composables/useAppearance': { useAppearance: () => ({ appearance: Vue.readonly(appearance), setAppearance() {} }) }
    }
    for (const name of ['close-circle.png', 'check-circle.png', 'zanwu1.png', 'auth_fail.png', 'video_preview.png']) {
      mocks[`@/assets/${name}`] = { default: `fixture-asset:${name}` }
    }
    const view = await mountComponent(`views/box/basePicManagement/${library}/index.vue`, {
      mocks,
      globals: {
        window, document,
        console: { log() {}, warn: (...args) => warnings.push(args), error: (...args) => warnings.push(args) },
        setTimeout: (fn, delay) => schedule(fn, delay, false),
        clearTimeout: id => timers.delete(id),
        setInterval: (fn, delay) => schedule(fn, delay, true),
        clearInterval: id => timers.delete(id),
        fetch() { assert.fail('network access is forbidden in this component check') }
      },
      api: new Proxy({
        async [`query${apiKind}LibInfo`]() {
          return { resData: { [`${fields}LibList`]: [{ id: libraryId, name: 'Fixture library' }] } }
        },
        async [`query${apiKind}Pictures`](params) {
          calls.refresh.push(plain(params))
          const pictures = calls.save.at(-1)?.[`${fields}List`] || []
          return { resData: { [`${fields}List`]: pictures.map((picture, id) => ({ ...picture, id })), totalCount: pictures.length } }
        },
        [`get${apiKind}Picture`](params) {
          calls.capture.push(plain(params))
          return new Promise(resolve => captureResponses.push(resolve))
        },
        async [`addLib${apiKind}`](params) {
          calls.save.push(plain(params))
        },
        async getChannelList(params) { calls.cameraList.push(plain(params)); return { resData: { rows: [channel] } } },
        async boxRequestLiveStream(params) {
          calls.request.push(plain(params))
          assert.equal(params.channelId, channel.videoChannelId)
          return { resData: { stream: { protocol, flvUrl: '/fixture/live.flv', webrtcUrl: '/fixture/whep', httpPort: 8080, rtcApiPort: 1985, keepAliveInterval: 10 } } }
        },
        async boxStreamStop(params) { calls.stop.push(plain(params)); return { resCode: 1 } },
        async boxStreamKeepAlive(params) { calls.heartbeat.push(plain(params)); return { resCode: 1 } }
      }, { get(target, key) { assert.ok(key in target, `unexpected business API: ${String(key)}`); return target[key] } }),
      message: { error: message => errors.push(message), warning: message => assert.fail(message) },
      wrap: Gallery => ({
        setup() {
          // Test-local Element registration; shared mounting helpers stay intact.
          Vue.getCurrentInstance().appContext.components['el-tree'] = Tree
          return () => Vue.h('fixture-theme-host', { 'data-theme': appearance.value.resolved }, [
            Vue.h(Gallery)
          ])
        }
      })
    })
    const flush = async () => { for (let i = 0; i < 4; i++) await view.settle() }
    const button = (label, within = view.root) => {
      const match = view.all(node => node.type === 'el-button' && text(node).trim() === label, within)[0]
      assert.ok(match, `expected button ${label}`)
      return match
    }
    const dialog = () => view.all(node => node.type === 'el-dialog' && node.props.title === 'basePic.captureAddTitle')[0]
    const openCapture = async () => {
      const open = button('basePic.captureAdd')
      assert.equal(open.props.disabled, false)
      open.props.onClick()
      await flush()
      assert.ok(dialog())
    }
    const status = () => view.all(node => node.props.role === 'status')
    const media = () => view.all(node => node.type === 'video')
    const selectChannel = async () => {
      view.all(node => hasClass(node, 'arrow-toggle'))[0].props.onClick()
      await flush()
      const row = view.all(node => hasClass(node, 'custom-tree-node') && text(node).includes(channel.channelName))[0]
      assert.ok(row, 'the parent renders an existing API channel')
      row.props.onDblclick()
      await flush()
      runTimeouts(100)
      await flush()
      if (protocol === 'httpflv') {
        transports.at(-1).emit(flv.Events.SCRIPTDATA_ARRIVED)
        runTimeouts(1000)
        await flush()
      }
    }
    const assertReleased = player => {
      assert.equal(player.stops, 1, 'one transport stop per viewer lifetime')
      if (protocol === 'httpflv') {
        assert.equal(player.unloaded, 1)
        assert.equal(player.detached, 1)
        assert.equal(player.destroyed, 1)
      }
    }
    let unmounted = false
    try {
      await flush()
      assert.equal(calls.refresh.length, 1, 'the page initially loads the selected gallery')
      await openCapture()
      assert.equal(calls.cameraList.length, 1)
      assert.equal(calls.request.length, 0, 'opening Capture does not start an unselected stream')
      await selectChannel()
      assert.equal(calls.request.length, 1)
      assert.equal(transports.length, 1)
      const first = transports[0]
      const originalVideo = media()[0]
      assert.ok(originalVideo)
      assert.equal(first.video, originalVideo)
      assert.equal(first.starts, 1)
      assert.equal(status().length, 0)
      assert.equal(view.all(node => hasClass(node, 'loading-spinner')).length, 0)
      const timerIdentity = [...timers.keys()]
      for (const [preference, resolved] of [['dark', 'dark'], ['system', 'dark'], ['system', 'light'], ['light', 'light']]) {
        document.documentElement.dataset.theme = resolved
        appearance.value = { preference, resolved }
        await flush()
        assert.equal(view.all(node => node.type === 'fixture-theme-host')[0].props['data-theme'], resolved)
        assert.equal(media()[0], originalVideo, 'a theme-only host update retains the media element')
        assert.equal(transports.length, 1, 'theme switching must not create another transport')
        assert.equal(first.stops, 0)
        assert.equal(calls.request.length, 1)
        assert.equal(calls.stop.length, 0)
        assert.deepEqual([...timers.keys()], timerIdentity, 'theme switching retains heartbeat/chase timers')
      }
      for (const timer of timers.values()) if (timer.repeat && timer.delay === 10000) timer.callback()
      await flush()
      assert.deepEqual(calls.heartbeat, [{ channelId: channel.videoChannelId, algorithmId: '' }])

      const container = view.all(node => hasClass(node, 'video-container'))[0]
      assert.equal(view.all(node => node.type === 'canvas', container).length, isItem ? 1 : 0)
      container.props.onMouseover()
      await flush()
      const stopButton = view.all(node => node.type === 'el-icon' && hasClass(node.parent, 'video-top-control'))[0]
      assert.ok(stopButton, 'real player exposes its stop action')
      stopButton.props.onClick()
      await flush()
      assert.equal(status().length, 1)
      assert.match(text(status()[0]), /common.stopPreview/)
      assert.equal(status()[0].parent, container, 'stopped status belongs to the same preview viewport')
      assertReleased(first)
      assert.equal(document.onmouseup, null, 'stopping also releases the rectangle mouse listener')
      assert.equal(timers.size, 0, 'stop clears viewer heartbeat and playback timers')
      assert.deepEqual(calls.stop, [{ channelId: channel.videoChannelId, algorithmId: '' }])

      await selectChannel()
      assert.equal(calls.cameraList.length, 1, 'replay reuses the selected existing channel list')
      assert.equal(calls.request.length, 2, 'same-channel double click acquires a fresh viewer')
      assert.equal(transports.length, 2)
      assert.equal(transports[1].starts, 1)
      assert.notEqual(media()[0], originalVideo, 'same-channel replay mounts a fresh media instance')
      assert.equal(status().length, 0, 'replay removes the stopped status')
      assert.equal(calls.stop.length, 1, 'unmounting the already stopped player does not double-release')
      dialog().props.onClose()
      await flush()
      assert.equal(dialog(), undefined)
      assert.equal(media().length, 0)
      assert.equal(status().length, 0)
      assertReleased(transports[1])
      assert.deepEqual(calls.stop, [
        { channelId: channel.videoChannelId, algorithmId: '' },
        { channelId: channel.videoChannelId, algorithmId: '' }
      ])
      assert.equal(timers.size, 0)
      assert.equal(document.onvisibilitychange, null, 'viewer visibility listener is removed on unmount')
      assert.equal(document.onmouseup, null, 'rectangle mouse listener is removed on close')

      await openCapture()
      await selectChannel()
      const capture = button('basePic.capture', dialog()).props.onClick
      const canvases = view.all(node => node.type === 'canvas', dialog())
      assert.equal(canvases.length, isItem ? 1 : 0)
      const defaultRect = { xRatio: 0.353801, yRatio: 0.242931, wRatio: 0.292398, hRatio: 0.514138 }
      const movedRect = { xRatio: 0.403509, yRatio: 0.305913, wRatio: 0.24269, hRatio: 0.451156 }
      const firstCapture = capture()
      if (isItem) {
        const [canvas] = canvases
        canvas.onmousedown({ offsetX: 242, offsetY: 95 })
        canvas.onmousemove({ offsetX: 276, offsetY: 119 })
        document.onmouseup()
      }
      const pending = [firstCapture, ...Array.from({ length: 5 }, () => capture())]
      const cameraId = channel.videoChannelId
      assert.deepEqual(calls.capture, isItem
        ? [{ cameraId, rect: defaultRect }, ...Array.from({ length: 4 }, () => ({ cameraId, rect: movedRect }))]
        : Array.from({ length: 5 }, () => ({ cameraId })))
      assert.deepEqual(errors, ['basePic.maxPhotosWarning'], 'in-flight captures reserve photo slots')
      const photos = captureResponses.map((resolve, index) => {
        const pictureUrl = `/fixture/photo-${index}.jpg`
        resolve({ resData: { pictureUrl } })
        return { pictureUrl, pictureName: '' }
      })
      await Promise.all(pending)
      await flush()
      assert.equal(view.all(node => hasClass(node, 'picture'), dialog()).length, 5)

      await button('action.save', dialog()).props.onClick()
      await flush()
      assert.deepEqual(calls.save, [{
        [`${fields}Operation`]: 1, [`${fields}LibId`]: libraryId, [`${fields}List`]: photos
      }])
      assert.equal(calls.refresh.length, 2, 'successful save refreshes the real gallery page')
      assert.deepEqual(calls.refresh[1], {
        [`${fields}LibIdList`]: [libraryId], pageNum: 1, pageSize: 10,
        ...(isItem ? {} : { personLibType: 1 })
      })
      assert.equal(view.all(node => node.type === 'el-image' && hasClass(node, 'grid-image')).length, 5)
      assert.equal(dialog(), undefined)
      assert.equal(media().length, 0)
      assertReleased(transports[2])
      assert.deepEqual(calls.stop[2], { channelId: cameraId, algorithmId: '' })
      assert.equal(timers.size, 0)
      assert.equal(document.onvisibilitychange, null)
      assert.equal(document.onmouseup, null)
      assert.equal(warnings.length, 0, 'no hidden stream, canvas or playback failures')
      view.unmount()
      unmounted = true
      await flush()
      assert.equal(calls.stop.length, 3)
      console.log(`Gallery capture passed: ${library} / ${protocol}`)
    } finally {
      if (!unmounted) view.unmount()
    }
  }
}
console.log('Both gallery pages passed capture, save and refresh checks, plus stop, replay and close cleanup for HTTP-FLV and WebRTC.')
