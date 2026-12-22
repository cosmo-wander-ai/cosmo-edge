import assert from 'node:assert/strict'
import { readFile } from 'node:fs/promises'
import { h, ref, reactive, provide, inject, getCurrentInstance } from 'vue'
import dagre from 'dagre'
import lodash from 'lodash'
import { mergeTaskParamSchemasByKey } from '../src/utils/taskParamOwnership.js'
import { mountComponent } from './helpers/mount_behavior_component.mjs'
import { collectFlowData, collectMetaDataParams, getAreaRuleSceneFallbacks, createNodeState, updateAtomicList, updateNodeConfig } from '../src/views/gam/countManagement/arrangeDetail/flow/nodeState.js'
import { behaviorFilterOptions } from '../src/views/gam/countManagement/arrangeDetail/flow/behaviorFilter.js'

const plain = value => JSON.parse(JSON.stringify(value))
const empty = { default: { render: () => null } }
const catalog = JSON.stringify({ questions: [{ id: 'q', version: 1, type: 'noul', instructions: 'original question' }], default: ['q'] })
const config = { params: [{ key: 'message', value: 'saved' }], webConfig: { labelList: [], labelFilterList: [], metaDataParams: [{ key: 'visual.catalog', type: 'visualQuestions', level: '2', value: catalog }], atomic: {} } }
const imported = { actionId: 'action-1', flowActionId: 'node-1', configObject: config, extension: { retained: true } }
const state = createNodeState(imported, { actionId: 'action-1', configObject: { stale: true } })
assert.ok(!Object.hasOwn(state.flowData, 'configObject'))
assert.ok(!Object.hasOwn(state.actionDetail, 'configObject'))
state.configObject.params[0].value = 'local'
assert.equal(imported.configObject.params[0].value, 'saved', 'editing cannot mutate imported templates')
const updated = updateNodeConfig([{ id: 'node-1', data: state }], 'node-1', config)
assert.equal(updated[0].data.configObject, config)
assert.ok(!Object.hasOwn(updated[0].data.flowData, 'configObject'))
assert.ok(!Object.hasOwn(updated[0].data.actionDetail, 'configObject'))

const originalAtomics = Object.freeze([
  Object.freeze({ position: 'first', atomicCode: 'a', atomicName: 'A', labelList: [] }),
  Object.freeze({ position: '7', atomicCode: 'old', atomicName: 'Old', labelList: [], retainedOnlyIfUntouched: true }),
  Object.freeze({ position: 'last', atomicCode: 'z', atomicName: 'Z', labelList: [] })
])
const replacementLabels = [{ class_name: 'helmet', used: true }]
const replacedAtomics = updateAtomicList(originalAtomics, { position: 7, atomicCode: 'new', atomicName: 'New', labelList: replacementLabels })
assert.deepEqual(replacedAtomics.map(item => item.position), ['first', '7', 'last'], 'atomic replacement preserves ordering and stringifies position')
assert.deepEqual(replacedAtomics[1], { position: '7', atomicCode: 'new', atomicName: 'New', labelList: replacementLabels })
assert.equal(replacedAtomics[0], originalAtomics[0], 'untouched entries keep their identity')
assert.equal(originalAtomics[1].atomicCode, 'old', 'atomic replacement does not mutate its input')
const appendedAtomics = updateAtomicList(originalAtomics, { position: 'added', labelList: null })
assert.deepEqual(appendedAtomics.at(-1), { position: 'added', atomicCode: '', atomicName: '', labelList: [] })
assert.deepEqual(appendedAtomics.slice(0, 3), originalAtomics, 'new atomic entries append after existing ones')
assert.equal(updateAtomicList(originalAtomics, {}), originalAtomics, 'a missing position is a no-op')

const extendedConfig = {
  ...plain(config), extension: { retained: true },
  webConfig: {
    ...plain(config.webConfig),
    atomic: { atomicCode: 'model', atomicNameI18nKey: 'resource.model.name', labelList: [], extension: true },
    metaDataParams: [{ key: 'threshold', nameI18nKey: 'resource.threshold', extension: true }]
  }
}
const extendedNode = { id: 'extended', type: 'customForm', data: createNodeState({ ...imported, configObject: extendedConfig }) }
const collected = collectFlowData([{ id: 'stage', type: 'stageGroup' }, extendedNode], [{ source: 'parent', target: 'extended' }])
assert.equal(collected.items.length, 1, 'stage decorations are not serialized')
assert.equal(collected.items[0].configObject, extendedNode.data.configObject, 'collection uses the canonical config without another editable copy')
assert.deepEqual(collected.items[0].configObject, extendedConfig)
assert.equal(collected.items[0].preFlowActionId, 'parent')
assert.deepEqual(collected.atomicCollected, [{ ...extendedConfig.webConfig.atomic, position: 'extended', atomicName: '' }])
assert.deepEqual(collectMetaDataParams([extendedNode]), extendedConfig.webConfig.metaDataParams)

// Main's shared save path must retain the image workflow's library ownership.
const metadataNode = (actionId, params, metadata) => ({
  type: 'customForm', data: { actionId, configObject: { params, webConfig: { metaDataParams: metadata } } }
})
const bodyBinding = { key: 'param.workClothesSet', defaultValue: 'workwear-1', nameI18nKey: 'workwear.group' }
const scoreLimit = { key: 'param.limitScore', defaultValue: '70' }
const libraryMetadataNodes = [
  { type: 'stageGroup', data: { configObject: { webConfig: { metaDataParams: [{ key: 'decoration' }] } } } },
  metadataNode('PA_00005', [], [
    { key: 'param.faceSet', defaultValue: 'stale-face' },
    { key: 'param.workClothesSet', defaultValue: 'stale-workwear' },
    { key: 'param.limitScore', defaultValue: '80' },
    { key: 'aiParam.person.confidence', defaultValue: '0.6' }
  ]),
  metadataNode('PB_00006', [{ key: 'match.libraryType', value: 'body' }], [
    { key: 'param.faceSet', defaultValue: 'unused-face' }, bodyBinding, scoreLimit
  ]),
  metadataNode('PB_00007', [], [{ key: 'pair.threshold', defaultValue: '' }])
]
const beforeCollection = plain(libraryMetadataNodes)
assert.deepEqual(collectMetaDataParams(libraryMetadataNodes), [
  { key: 'aiParam.person.confidence', defaultValue: '0.6' }, bodyBinding, scoreLimit,
  { key: 'pair.threshold', defaultValue: '' }
], 'saving excludes stale/irrelevant bindings, keeps the match-node values and preserves an explicitly cleared pair threshold')
assert.deepEqual(libraryMetadataNodes, beforeCollection, 'metadata collection must not mutate editor state')

// Render the real components and run Dagre layout. Vue Flow's DOM renderer
// and Element Plus controls are substituted by the harness.
for (const linkage of [false, true]) {
  const graphs = []
  const flowKey = Symbol('testFlow')
  const documentListeners = new Set()
  let confirmation = 'confirm'
  let finishConfirmation
  const action = { id: 'action-1', actionName: 'Canonical action', actionType: 1, inputParamConfig: JSON.stringify([{ key: 'message', name: 'Message', type: 'text', level: '1', defaultValue: 'default' }, { key: 'visual.catalog', type: 'visualQuestions', level: '2', defaultValue: '' }]) }
  const workflow = [
    { ...plain(imported), actionName: 'Saved action', actionNameI18nKey: 'actions.first', remark: '', preFlowActionId: '-1' },
    { ...plain(imported), flowActionId: 'node-2', actionName: 'Saved action', remark: '', preFlowActionId: 'node-1' }
  ]
  const props = linkage
    ? { width: 1000, height: 700, actionList: [action], strategyId: 'strategy-1', workFlow: JSON.stringify(workflow) }
    : { width: 1000, height: 700, actionList: [action], algorithmData: { algorithmCode: 'scene-1', algorithmProcessdata: JSON.stringify(workflow), atomicList: '[]' } }
  const canvasProps = reactive([plain(props), plain(props)])
  const visible = ref([true, true])
  const canvases = []
  let id = 0
  const mocks = {
    '@vue-flow/core': {
      VueFlow: {
        props: ['nodes', 'edges', 'nodeTypes', 'edgeTypes'], emits: ['update:nodes', 'update:edges'],
        setup(props, { attrs }) {
          const graph = inject(flowKey)
          graph.owner = getCurrentInstance().parent
          const editorKey = Object.getOwnPropertySymbols(graph.owner.provides).find(key => key.description === 'flowEditor')
          graph.editor = inject(editorKey)
          return () => {
            graph.nodes = props.nodes
            graph.edges = props.edges
            return h('flow-fixture', { ...attrs, graph }, [
              ...props.nodes.map(node => h('node-fixture', { id: node.id, key: node.id }, [
                h(props.nodeTypes[node.type], { id: node.id, data: node.data })
              ])),
              ...props.edges.map(edge => h('edge-fixture', { id: edge.id, key: edge.id }, [
                h(props.edgeTypes[edge.type], { id: edge.id, sourceX: 0, sourceY: 0, targetX: 100, targetY: 0, sourcePosition: 'right', targetPosition: 'left' })
              ]))
            ])
          }
        }
      },
      useVueFlow: () => {
        const graph = { nodes: [], edges: [] }
        graphs.push(graph)
        provide(flowKey, graph)
        return { onPaneReady(callback) {
          Promise.resolve().then(() => callback({
            setViewport(viewport) { graph.viewport = { ...viewport } },
            getViewport() { return graph.viewport || { x: 0, y: 0, zoom: 1 } },
            setCenter() {}, fitView() {}
          }))
        } }
      },
      Handle: empty.default, Position: { Left: 'left', Right: 'right' },
      BaseEdge: empty.default,
      EdgeLabelRenderer: { setup: (_, { slots }) => () => slots.default?.() },
      getBezierPath: () => ['', 50, 0], getSmoothStepPath: () => ['', 50, 0]
    },
    'element-plus': {
      ElMessage: () => {},
      ElMessageBox: { confirm: () => confirmation === 'pending'
        ? new Promise(resolve => { finishConfirmation = resolve })
        : confirmation === 'cancel' ? Promise.reject('cancel') : Promise.resolve() }
    },
    '@vue-flow/background': { Background: empty.default },
    '@vue-flow/controls': { Controls: empty.default },
    '@vue-flow/core/dist/style.css': {}, '@vue-flow/controls/dist/style.css': {},
    dagre: { default: dagre }, lodash: { default: lodash },
    uuid: { v4: () => `id-${++id}` },
    '@/components/eventBus.js': { default: {
      $on(name) { assert.ok(!/^(flow|edgeMenu):/.test(name), 'graph listeners must be canvas-scoped') },
      $off() {},
      $emit(name) { assert.ok(!/^(flow|edgeMenu):/.test(name), 'graph operations must be canvas-scoped') }
    } },
    '@element-plus/icons-vue': Object.fromEntries(['QuestionFilled', 'ArrowDown', 'ArrowRight', 'CirclePlus', 'CircleClose'].map(name => [name, empty.default])),
    '@/components/TreeSelect.vue': { default: {
      props: ['modelValue', 'data'], emits: ['update:modelValue'],
      setup(props, { emit }) {
        return () => h('tree-select-fixture', { ...props, activate: value => emit('update:modelValue', value) })
      }
    } },
    './TreeSelectMultiple.vue': empty, 'tree-transfer-vue3': { default: empty.default }
  }
  const entry = linkage ? 'views/box/strategyManagement/components/ArrangeFlow.vue' : 'views/gam/countManagement/arrangeDetail/flow/ArrangeFlow.vue'
  const editor = await mountComponent(entry, {
    mocks,
    wrap: component => ({
      setup: () => () => h('editors', canvasProps.map((props, index) => visible.value[index]
        ? h(component, { ...props, key: index, ref: value => { canvases[index] = value } }) : null))
    }),
    globals: {
      requestAnimationFrame(callback) { return Promise.resolve().then(callback) },
      document: {
        addEventListener(name, callback) { documentListeners.add(callback) },
        removeEventListener(name, callback) { documentListeners.delete(callback) }
      },
      localStorage: {
        getItem: () => JSON.stringify([{ key: 'stale-global', name: 'Stale parameter', type: 'select', options: [{ name: 'Legacy', value: 'legacy' }] }]),
        setItem() { assert.fail('collecting a node must not persist a localStorage snapshot') }
      }
    }
  })
  const savedItems = (index = 0) => {
    const payload = canvases[index].saveFlowData()
    return JSON.parse(linkage ? payload.workFlow : payload.algorithmProcessdata)
  }
  const graphRoot = (index = 0) => editor.all(node => node.type === 'flow-fixture' && node.props.graph === graphs[index])[0]
  const cardRoot = (id, index = 0) => editor.all(node => node.type === 'node-fixture' && node.props.id === id, graphRoot(index))[0]
  const click = node => { assert.ok(node, 'expected rendered control'); node.props.onClick({ stopPropagation() {} }) }
  const hasClass = (node, name) => typeof node.props.class === 'string' && node.props.class.split(' ').includes(name)
  const viewTools = (index = 0) => editor.all(node => hasClass(node, 'flow-view-tools'))[index]
  const nodeControl = (id, name, index = 0) => editor.all(node => hasClass(node, name), cardRoot(id, index))[0]
  const edgeControl = (edgeId, name, index = 0) => {
    const root = editor.all(node => node.type === 'edge-fixture' && node.props.id === edgeId, graphRoot(index))[0]
    return editor.all(node => hasClass(node, name), root)[0]
  }
  const openNode = (id, index = 0) => click(nodeControl(id, 'node-card', index))
  const input = () => editor.all(node => node.type === 'el-input')[0]
  const dialogRoots = () => [...editor.teleportTargets.values()].flatMap(root => editor.all(node => node.type === 'el-dialog' && node.props.modelValue, root))
  const chooseAction = () => click(editor.all(node => hasClass(node, 'item-action'), dialogRoots()[0])[0])
  const reload = (items, index = 0) => {
    if (linkage) {
      canvasProps[index].strategyId += '-next'
      canvasProps[index].workFlow = JSON.stringify(items)
    } else {
      canvasProps[index].algorithmData = { ...canvasProps[index].algorithmData, algorithmProcessdata: JSON.stringify(items) }
    }
  }
  const findComponent = (vnode, name) => {
    if (vnode?.component?.type.__name === name) return vnode.component
    if (vnode?.component) return findComponent(vnode.component.subTree, name)
    return Array.isArray(vnode?.children) ? vnode.children.map(child => findComponent(child, name)).find(Boolean) : undefined
  }
  try {
    assert.equal(graphs.length, 2, 'each canvas owns a flow instance')
    for (const graph of graphs) {
      const actions = graph.nodes.filter(node => node.type === 'customForm')
      assert.ok(actions[0].position.x < actions[1].position.x, 'successive actions occupy separate columns')
    }
    assert.deepEqual(savedItems().map(item => item.configObject), [config, config], 'untouched node JSON round-trips')
    assert.equal(savedItems()[0].actionName, linkage ? 'Saved action' : 'Canonical action', 'page-specific action names are preserved')
    for (const node of graphs[0].nodes.filter(node => node.type === 'customForm')) {
      assert.ok(Object.hasOwn(node.data, 'configObject'))
      assert.ok(!Object.hasOwn(node.data.flowData, 'configObject'))
      assert.ok(!Object.hasOwn(node.data.actionDetail, 'configObject'))
    }
    const secondBefore = savedItems(1)
    openNode('node-1')
    await editor.settle()
    assert.equal(input().props.modelValue, 'saved', 'real node opens its own panel')
    {
      assert.equal(graphs[0].viewport.zoom, 1, 'both editors initialize at natural reading scale')
      graphRoot().props.onMove({ event: null, flowTransform: { x: 20, y: 30, zoom: 0.8 } })
      await editor.settle()
      assert.equal(editor.all(node => hasClass(node, 'flow-zoom-value'), viewTools())[0].text, '80%', 'Vue Flow move payload updates the visible zoom without NaN')
      click(editor.all(node => hasClass(node, 'flow-view-button'), viewTools())[0])
      await editor.settle()
      assert.equal(graphs[0].viewport.zoom, 1, 'the reading control restores actual-size text')
      const panel = () => editor.all(node => hasClass(node, 'node-detail-panel'))[0]
      assert.ok(hasClass(panel(), 'is-docked'), 'configuration starts in the reserved right dock')
      input().props.activate('preserved-between-panel-modes')
      click(editor.all(node => hasClass(node, 'panel-mode'), panel())[0])
      await editor.settle()
      assert.ok(!hasClass(panel(), 'is-docked'), 'floating mode remains available for movable configuration')
      assert.equal(input().props.modelValue, 'preserved-between-panel-modes', 'undocking preserves pending form input')
      click(editor.all(node => hasClass(node, 'panel-mode'), panel())[0])
      await editor.settle()
      assert.ok(hasClass(panel(), 'is-docked'))
      assert.equal(input().props.modelValue, 'preserved-between-panel-modes', 'docking preserves pending form input')
      assert.equal(graphs[0].viewport.zoom, 1, 'panel presentation changes do not shrink node text')
    }
    input().props.activate('edited-before-debounce')
    let saved = savedItems()
    assert.equal(saved[0].configObject.params[0].value, 'edited-before-debounce', 'immediate save flushes the panel')
    assert.equal(saved[1].configObject.params[0].value, 'saved', 'sibling config is detached')
    assert.deepEqual(saved[0].extension, { retained: true })
    assert.equal(saved[0].actionNameI18nKey, 'actions.first')
    openNode('node-2')
    await editor.settle()
    input().props.activate('second-edit')
    openNode('node-1')
    await editor.settle()
    assert.equal(input().props.modelValue, 'edited-before-debounce')
    assert.equal(savedItems()[1].configObject.params[0].value, 'second-edit', 'switching nodes collects the outgoing panel')

    if (!linkage) {
      editor.all(n => n.type === 'el-input' && n.props.modelValue === 'original question')[0].props.activate('latest question')
      const metadata = plain(canvases[0].saveMetaDataParams())
      assert.equal(JSON.parse(metadata.find(p => p.position === 'node-1').value).questions[0].instructions, 'latest question', 'metadata save flushes current question edits before debounce')
    }

    graphs[0].editor.updateAtomic({ position: 'node-1', atomicCode: 'model-1' })
    graphs[0].editor.updateAtomic({ position: 'node-2', atomicCode: 'model-2' })
    await editor.settle()
    assert.deepEqual(plain(findComponent(graphs[0].owner.subTree, 'NodeDetailPanel').props.atomicList).map(item => item.position), ['node-1', 'node-2'])
    confirmation = 'cancel'
    click(nodeControl('node-1', 'node-delete'))
    await editor.settle()
    assert.equal(savedItems().length, 2, 'cancel does not change the graph or panel')
    assert.equal(input().props.modelValue, 'edited-before-debounce')
    confirmation = 'confirm'
    click(nodeControl('node-1', 'node-delete'))
    await editor.settle()
    assert.equal(editor.all(node => node.type === 'el-input').length, 0, 'deleting the current node closes its panel')
    assert.deepEqual(savedItems().map(item => [item.flowActionId, item.preFlowActionId]), [['node-2', '-1']])
    openNode('node-2')
    await editor.settle()
    assert.deepEqual(plain(findComponent(graphs[0].owner.subTree, 'NodeDetailPanel').props.atomicList).map(item => item.position), ['node-2'], 'deleted node atomics are removed')
    click(editor.all(node => hasClass(node, 'panel-close'))[0])
    await editor.settle()

    // Menus, dialogs and graph mutations stay within the initiating canvas.
    let insertEdge = graphs[0].edges.find(edge => edge.source === '-1').id
    const otherEdge = graphs[1].edges[0].id
    click(edgeControl(insertEdge, 'edge-action-button'))
    click(edgeControl(otherEdge, 'edge-action-button', 1))
    await editor.settle()
    assert.equal(editor.all(node => hasClass(node, 'edge-menu')).length, 2, 'different canvases can keep independent menus')
    click(edgeControl(insertEdge, 'menu-item'))
    await editor.settle()
    assert.equal(dialogRoots().length, 1)
    chooseAction()
    await editor.settle()
    const inserted = savedItems().find(item => item.flowActionId !== 'node-2')
    assert.equal(inserted.preFlowActionId, '-1')
    const insertedData = graphs[0].nodes.find(node => node.id === inserted.flowActionId).data
    assert.equal(insertedData.flowData.flowActionId, inserted.flowActionId, 'a reused template must not duplicate its original node ID')
    assert.equal(insertedData.actionDetail.flowActionId, inserted.flowActionId)
    assert.deepEqual(inserted.extension, { retained: true })
    assert.equal(savedItems().find(item => item.flowActionId === 'node-2').preFlowActionId, inserted.flowActionId)
    assert.deepEqual(savedItems(1), secondBefore, 'insertion leaves the other canvas unchanged')

    // Existing saved branches remain editable through the visible edge menu.
    const branchNode = 'saved-branch'
    reload([...savedItems(), {
      ...plain(imported), flowActionId: branchNode, actionName: 'Saved branch',
      remark: '', preFlowActionId: '-1'
    }])
    await editor.settle()
    assert.equal(graphs[0].edges.filter(edge => edge.source === '-1').length, 2)
    assert.equal(graphs[0].nodes.filter(node => node.type === 'end').length, 2)
    assert.deepEqual(savedItems().find(item => item.flowActionId === branchNode).configObject, config)
    const branchEndEdge = graphs[0].edges.find(edge => edge.source === branchNode).id
    click(edgeControl(branchEndEdge, 'edge-action-button'))
    await editor.settle()
    click(edgeControl(branchEndEdge, 'menu-item'))
    await editor.settle()
    assert.equal(dialogRoots().length, 1)
    chooseAction()
    await editor.settle()
    const branchInserted = savedItems().find(item => item.preFlowActionId === branchNode)
    assert.ok(branchInserted, 'a node can be inserted into a saved branch')
    assert.equal(graphs[0].edges.filter(edge => edge.source === '-1').length, 2)
    assert.equal(graphs[0].nodes.filter(node => node.type === 'end').length, 2)
    assert.deepEqual(savedItems(1), secondBefore, 'editing a loaded branch leaves the other canvas unchanged')
    openNode(branchNode)
    await editor.settle()
    input().props.activate('edited-saved-branch')
    const savedBranches = savedItems()
    assert.equal(savedBranches.find(item => item.flowActionId === branchNode).configObject.params[0].value, 'edited-saved-branch')
    assert.deepEqual(savedBranches.find(item => item.flowActionId === branchNode).extension, { retained: true })
    reload(savedBranches)
    await editor.settle()
    assert.deepEqual(savedItems(), savedBranches, 'saved branches, inserted nodes and extension fields round-trip')
    assert.equal(graphs[0].nodes.filter(node => node.type === 'end').length, 2)
    openNode(branchInserted.flowActionId)
    await editor.settle()
    const branchEdge = graphs[0].edges.find(edge => edge.target === branchNode).id
    click(edgeControl(branchEdge, 'edge-action-button'))
    await editor.settle()
    const branchRoot = editor.all(node => node.type === 'edge-fixture' && node.props.id === branchEdge, graphRoot())[0]
    click(editor.all(node => hasClass(node, 'menu-item'), branchRoot)[1])
    await editor.settle()
    assert.equal(savedItems().some(item => item.flowActionId === branchNode), false)
    assert.equal(savedItems().some(item => item.flowActionId === branchInserted.flowActionId), false)
    assert.equal(graphs[0].nodes.filter(node => node.type === 'end').length, 1)
    assert.equal(editor.all(node => node.type === 'el-input').length, 0, 'following-flow deletion closes the affected panel')

    const reopened = savedItems()
    canvases[0].clearFlow()
    await editor.settle()
    assert.equal(savedItems().length, 0)
    assert.equal(graphs[0].edges.length, 0)
    reload(reopened)
    await editor.settle()
    assert.deepEqual(savedItems(), reopened, 'save/clear/reload round-trips')
    openNode('node-2')
    await editor.settle()
    input().props.activate('must-not-leak-to-next-strategy')
    reload(workflow)
    await editor.settle()
    assert.equal(editor.all(node => node.type === 'el-input').length, 0, 'strategy/template replacement closes the old panel')
    assert.equal(savedItems()[1].configObject.params[0].value, 'saved')
    assert.deepEqual(savedItems(1), secondBefore, 'configuration, atomic updates and removal are isolated')

    canvasProps[1].actionList = null
    await editor.settle()
    assert.deepEqual(savedItems(1), secondBefore, 'an unavailable action catalog keeps saved node names')

    canvasProps[0].actionList = [action, { ...action, actionName: 'Last label', inputParamConfig: '[]' }]
    reload([{ ...workflow[0], inputParamConfig: 'stale' }])
    await editor.settle()
    const duplicate = graphs[0].nodes.find(node => node.id === 'node-1').data
    assert.equal(duplicate.actionDetail.actionName, linkage ? 'Saved action' : 'Last label')
    assert.equal(duplicate.actionDetail.inputParamConfig, action.inputParamConfig)
    assert.deepEqual(savedItems(), secondBefore.slice(0, 1), 'duplicate IDs retain the first schema and original save policy')

    // The special branch schema belongs to each editor, even for a fresh insertion.
    canvasProps[0].actionList = [{ id: 'BA_90002', actionName: 'Branch', actionType: 2, inputParamConfig: '[]' }]
    reload([])
    await editor.settle()
    const emptyEdge = graphs[0].edges[0].id
    click(edgeControl(emptyEdge, 'edge-action-button'))
    await editor.settle()
    click(edgeControl(emptyEdge, 'menu-item'))
    await editor.settle()
    chooseAction()
    await editor.settle()
    const [branch] = savedItems()
    const [condition] = JSON.parse(branch.inputParamConfig)
    assert.equal(condition.type, 'condition')
    assert.equal(condition.name, linkage ? '条件配置' : 'glossary.conditionConfig')
    assert.deepEqual(branch.configObject, { params: [], webConfig: { labelList: [], labelFilterList: [], metaDataParams: [], atomic: {} } })
    reload([branch])
    await editor.settle()
    assert.deepEqual(savedItems(), [branch], 'a fresh branch keeps its schema after reopening')
    assert.deepEqual(savedItems(1), secondBefore)

    // Exercise condition editing through the real canvas, detail panel and form.
    // A stale browser value is present throughout, including linkage canvases.
    const metadata = [
      { params: [
        { key: 'custom.mode', name: 'Mode', type: 'select', options: [{ name: 'Red', value: 'red' }, { name: 'Blue', value: 'blue' }] },
        { key: 'custom.tags', name: 'Tags', type: 'check', options: [{ name: 'Tag A', value: 'tag-a' }, { name: 'Tag B', value: 'tag-b' }] },
        { key: 'node.only', name: 'Node parameter', type: 'text', level: '1' },
        { key: 'threshold.only', name: 'Threshold', type: 'text', level: '2' }
      ] },
      { params: [{ key: 'custom.status', name: 'Status', type: 'radio', options: [{ name: 'Ready', value: 'ready' }, { name: 'Busy', value: 'busy' }] }] }
    ]
    const conditionAction = { id: 'condition-action', actionName: 'Condition', actionType: 1, inputParamConfig: JSON.stringify([{ key: 'condition', name: 'Condition', type: 'condition', level: '1' }]) }
    const initialConditions = [0, 1].map(index => ({
      key: `saved-${index}`, level: 1, type: 11,
      keyL: linkage ? 'stale-global' : index === 0 ? 'custom.mode' : 'custom.status',
      keyR: linkage ? 'legacy' : index === 0 ? 'red' : 'ready',
      rightType: !linkage && index === 1 ? 'radio' : 'select', list: [], showTools: false
    }))
    for (const index of [0, 1]) {
      canvasProps[index].actionList = [conditionAction]
      if (!linkage) canvasProps[index].algorithmMetadata = plain(metadata[index])
      reload(workflow.map(item => ({
        ...item, actionId: conditionAction.id, actionName: 'Condition',
        configObject: { params: [], webConfig: { labelList: [], labelFilterList: [], metaDataParams: [], atomic: {} }, condition: plain(initialConditions[index]) }
      })), index)
    }
    await editor.settle()
    for (const index of [0, 1]) openNode('node-1', index)
    await editor.settle()
    const canvasRoot = (index = 0) => {
      let root = graphRoot(index)
      while (root && !hasClass(root, 'page-main')) root = root.parent
      assert.ok(root, 'each graph and its docked/floating panel share a canvas container')
      return root
    }
    const conditionRows = (index = 0) => editor.all(node => hasClass(node, 'condition-row'), canvasRoot(index))
    const leftSelect = (row = 0, index = 0) => editor.all(node => node.type === 'tree-select-fixture', conditionRows(index)[row])[0]
    const rightSelect = (row = 0, index = 0) => editor.all(node => node.type === 'el-select' && hasClass(node, 'condition-select'), conditionRows(index)[row])[0]
    const operationSelect = (row = 0, index = 0) => editor.all(node => node.type === 'el-select' && hasClass(node, 'operation-select'), conditionRows(index)[row])[0]
    const taskCandidates = (index = 0) => plain(leftSelect(0, index).props.data.find(item => item.id === -2)?.children || []).map(item => [item.id, item.label])
    const selectCandidates = select => editor.all(node => node.type === 'el-option', select).map(node => [node.props.value, node.props.label])
    const conditionTool = async (rowIndex, toolIndex) => {
      const row = conditionRows()[rowIndex]
      row.props.onMouseenter({ target: { blur() {} } })
      await editor.settle()
      const tools = editor.all(node => hasClass(node, 'tool-buttons'), row)[0]
      click(editor.all(node => node.type === 'el-button', tools)[toolIndex])
      await editor.settle()
    }
    const conditionValue = (index = 0) => savedItems(index)[0].configObject.condition
    const otherConditionsBefore = savedItems(1)
    assert.deepEqual(conditionValue(), initialConditions[0], 'opening conditions preserves their saved JSON')
    assert.deepEqual(taskCandidates(), linkage ? [] : [['custom.mode', 'Mode'], ['custom.tags', 'Tags']], 'left candidates contain only this canvas custom parameters')
    assert.deepEqual(taskCandidates(1), linkage ? [] : [['custom.status', 'Status']], 'a second canvas owns a distinct parameter set')
    assert.deepEqual(selectCandidates(rightSelect()), linkage ? [] : [['red', 'Red'], ['blue', 'Blue']], 'right candidates ignore stale browser metadata')
    assert.deepEqual(selectCandidates(rightSelect(0, 1)), linkage ? [] : [['ready', 'Ready'], ['busy', 'Busy']])
    assert.deepEqual(selectCandidates(operationSelect()).map(([value]) => value), [11, 12, 13, 14, 15, 16], 'comparison operation codes remain stable')

    if (!linkage) {
      canvasProps[0].algorithmMetadata.params[0].options[0].name = 'Scarlet'
      canvasProps[0].algorithmMetadata.params[0].options.push({ name: 'Green', value: 'green' })
      await editor.settle()
      assert.deepEqual(selectCandidates(rightSelect()), [['red', 'Scarlet'], ['blue', 'Blue'], ['green', 'Green']], 'in-place enum edits immediately update candidates')
      assert.deepEqual(conditionValue(), initialConditions[0], 'enum edits preserve the selected value and operation')
      assert.deepEqual(selectCandidates(rightSelect(0, 1)), [['ready', 'Ready'], ['busy', 'Busy']], 'enum edits remain inside their canvas')

      canvasProps[0].algorithmMetadata = { params: [{ key: 'custom.mode', name: 'Replacement mode', type: 'select', options: [{ name: 'Purple', value: 'purple' }] }] }
      await editor.settle()
      assert.deepEqual(taskCandidates(), [['custom.mode', 'Replacement mode']], 'replacing metadata refreshes the left candidates')
      assert.deepEqual(selectCandidates(rightSelect()), [['purple', 'Purple']], 'replacing metadata refreshes the right candidates')
      assert.deepEqual(conditionValue(), initialConditions[0], 'a candidate change does not reset saved selections that are no longer listed')

      canvasProps[0].algorithmMetadata.params = []
      await editor.settle()
      assert.deepEqual(taskCandidates(), [], 'switching to empty metadata clears custom candidates')
      assert.deepEqual(selectCandidates(rightSelect()), [], 'empty metadata clears enum candidates')
      assert.deepEqual(taskCandidates(1), [['custom.status', 'Status']], 'clearing metadata leaves another canvas intact')
      assert.deepEqual(conditionValue(), initialConditions[0], 'clearing candidates does not rewrite the saved condition')

      canvasProps[0].algorithmMetadata = plain(metadata[0])
      await editor.settle()
      leftSelect().props.activate('custom.tags')
      await editor.settle()
      assert.equal(rightSelect().props.multiple, true, 'selecting a check parameter uses multiple values')
      assert.deepEqual(selectCandidates(rightSelect()), [['tag-a', 'Tag A'], ['tag-b', 'Tag B']])
      assert.deepEqual(selectCandidates(operationSelect()).map(([value]) => value), [31, 32], 'contains operation codes remain stable')
      operationSelect().props.activate(31)
      rightSelect().props.activate(['tag-a'])
      await editor.settle()
      assert.equal(conditionValue().type, 31)
      assert.deepEqual(conditionValue().keyR, ['tag-a'])
    }

    const singleCondition = conditionValue()
    await conditionTool(0, 0)
    assert.equal(conditionRows().length, 2, 'adding to a leaf creates a condition group')
    assert.equal(conditionValue().type, 2, 'new groups keep the AND operation code')
    assert.deepEqual(conditionValue().list[0], { ...singleCondition, level: 2 }, 'grouping preserves the existing condition identity, operation and values')
    const logicalButton = () => editor.all(node => hasClass(node, 'condition-btn'), canvasRoot())[0]
    for (const expected of [3, 1, 2]) {
      click(logicalButton())
      await editor.settle()
      assert.equal(conditionValue().type, expected, 'logical operations retain their numeric codes and wrap order')
    }
    click(editor.all(node => hasClass(node, 'add-icon'), canvasRoot())[0])
    await editor.settle()
    assert.equal(conditionRows().length, 3, 'adding to a group appends a condition')
    const groupedItems = savedItems()
    assert.deepEqual(groupedItems.map(item => item.flowActionId), ['node-1', 'node-2'], 'condition editing retains flow node IDs')
    assert.equal(new Set(groupedItems[0].configObject.condition.list.map(item => item.key)).size, 3, 'added conditions have distinct persistent IDs')
    openNode('node-2')
    await editor.settle()
    openNode('node-1')
    await editor.settle()
    assert.deepEqual(savedItems(), groupedItems, 'switching nodes and reopening preserves grouped condition JSON')
    reload(groupedItems)
    await editor.settle()
    openNode('node-1')
    await editor.settle()
    assert.deepEqual(savedItems(), groupedItems, 'saving and reloading preserves condition JSON, IDs and operation codes')
    assert.equal(conditionRows().length, 3)

    await conditionTool(1, 1)
    assert.equal(conditionRows().length, 2, 'deleting a condition removes only that leaf')
    assert.deepEqual(conditionValue().list.map(item => item.key), [singleCondition.key, groupedItems[0].configObject.condition.list[2].key])
    await conditionTool(1, 1)
    assert.equal(conditionRows().length, 1, 'a group with one remaining child merges back into a leaf')
    assert.deepEqual(conditionValue(), singleCondition, 'merging restores the original condition JSON')
    click(editor.all(node => hasClass(node, 'panel-close'), canvasRoot())[0])
    await editor.settle()
    openNode('node-1')
    await editor.settle()
    assert.deepEqual(conditionValue(), singleCondition, 'the merged condition survives closing and reopening')
    assert.deepEqual(savedItems(1), otherConditionsBefore, 'condition edits never change another canvas')

    for (const index of [0, 1]) {
      canvasProps[index].actionList = [action]
      reload(workflow, index)
    }
    await editor.settle()
    assert.deepEqual(savedItems(1), secondBefore)

    confirmation = 'pending'
    click(nodeControl('node-1', 'node-delete'))
    const saveAfterUnmount = canvases[0].saveFlowData
    const beforeUnmount = saveAfterUnmount()
    visible.value[0] = false
    await editor.settle()
    finishConfirmation()
    await editor.settle()
    assert.deepEqual(saveAfterUnmount(), beforeUnmount, 'a late confirmation cannot mutate an unmounted canvas')
    assert.deepEqual(savedItems(1), secondBefore)
  } finally { editor.unmount() }
  assert.equal(documentListeners.size, 0, 'edge/document listeners are removed on unmount')
}

// Preserve saved selections and ensure grouping nodes do not disable their
// descendants in the accessibility tree. Actual transfer clicks are covered by
// the device browser acceptance; this fixture only observes the real SFC data.
for (const key of ['algs', 'strageAlgorithms']) {
  const savedSelection = [{ channelId: 'channel-1', algorithmId: 'selected-algorithm' }]
  const alarmForm = await mountComponent('views/gam/countManagement/arrangeDetail/flow/DynamicForm.vue', {
    props: {
      actionDetail: {
        actionId: 'LA_AlarmData_Code', flowActionId: 'alarm-node',
        inputParamConfig: JSON.stringify([{ key, type: 'taskList', name: 'Algorithms', level: '1', defaultValue: '[]' }])
      },
      configObject: { params: [{ key, value: JSON.stringify(savedSelection) }], webConfig: {} }
    },
    mocks: {
      './ConditionView.vue': empty, './TreeSelectMultiple.vue': empty,
      uuid: { v4: () => 'fixture-id' }, lodash: { default: lodash },
      '@/components/eventBus.js': { default: { $emit() {}, $on() {}, $off() {} } },
      '@element-plus/icons-vue': Object.fromEntries(['QuestionFilled', 'ArrowDown', 'ArrowRight', 'CirclePlus', 'CircleClose'].map(name => [name, empty.default])),
      'tree-transfer-vue3': {
        default: { props: ['fromData', 'toData'], render() { return h('transfer-data-fixture', { fromData: this.fromData, toData: this.toData }) } }
      }
    },
    api: {
      getChannelList: async () => ({ resData: { rows: [{
        videoChannelId: 'channel-1', channelName: 'Channel', taskList: [
          { algorithmId: 'available-algorithm', algorithmName: 'Available' },
          { algorithmId: 'selected-algorithm', algorithmName: 'Selected' }
        ]
      }] } })
    }
  })
  try {
    await alarmForm.settle()
    const transfer = alarmForm.all(node => node.type === 'transfer-data-fixture')[0]
    for (const side of ['fromData', 'toData']) {
      const [group] = transfer.props[side]
      assert.equal(group.id, 'channel-1')
      assert.notEqual(group.disabled, true, 'channel groups cannot impose aria-disabled on algorithm descendants')
      assert.equal(group.children.length, 1)
      assert.notEqual(group.children[0].disabled, true, 'algorithm leaves remain selectable')
    }
    const saved = alarmForm.instance.submitForm().params.find(param => param.key === key)
    assert.deepEqual(JSON.parse(saved.value), savedSelection, 'saving preserves only channelId/algorithmId pairs')
  } finally { alarmForm.unmount() }
}

// Joint model scores must remain separate from the person class, and every
// visible behavior selection must survive serialization and scenario overrides.
const behaviorScores = [
  { class_name: 'smoking', nameCN: '抽烟' },
  { class_name: 'sleep', nameCN: '睡岗' },
  { class_name: 'fall', nameCN: '跌倒' },
  { class_name: 'normal', nameCN: '正常' }
]
const targetLabel = { atomicCode: 'joint-model', labelCode: 'person', labelName: 'person', sideMinIsEnable: '1' }
const detector = { atomicCode: 'joint-model', atomicName: 'Joint Person Model', labelList: [{ label: '0', class_name: 'person', nameCN: 'person' }] }
const mountBehaviorFilter = (atomicList, configObject, sceneParams = [], actionId = 'BA_00002') => mountComponent(
  'views/gam/countManagement/arrangeDetail/flow/DynamicForm.vue', {
    props: {
      actionDetail: {
        actionId, flowActionId: 'category-filter',
        inputParamConfig: JSON.stringify([{ key: 'label', type: 'labelFilterList', name: 'Label', level: '1' }])
      },
      atomicList,
      sceneParams,
      configObject
    },
    mocks: {
      './ConditionView.vue': empty, './TreeSelectMultiple.vue': empty,
      uuid: { v4: () => 'fixture-id' }, lodash: { default: lodash },
      '@element-plus/icons-vue': Object.fromEntries(['QuestionFilled', 'ArrowDown', 'ArrowRight', 'CirclePlus', 'CircleClose'].map(name => [name, empty.default])),
      'tree-transfer-vue3': empty
    }
  }
)
const initialFilter = { params: [], webConfig: { labelFilterList: [targetLabel] } }
const behaviorSelects = (form) => form.all(node => node.type === 'el-select' && Object.hasOwn(node.props, 'multiple'))
const jointAtomicList = [{ ...detector, behaviorScores }]
assert.deepEqual(behaviorFilterOptions(
  [{ ...detector, position: 'detector', behaviorScores: behaviorScores.slice(0, 2) },
    { ...detector, position: 'other-branch', behaviorScores: behaviorScores.slice(2) }],
  [{ source: 'detector', target: 'tracker' }, { source: 'tracker', target: 'category-filter' }],
  'category-filter'
), behaviorScores.slice(0, 2), 'only upstream detectors provide behavior choices')
const initialBehaviorForm = await mountBehaviorFilter(jointAtomicList, initialFilter)
let savedBehaviorConfig
try {
  const [behaviorSelect] = behaviorSelects(initialBehaviorForm)
  assert.deepEqual(initialBehaviorForm.all(node => node.type === 'el-option', behaviorSelect).map(node => node.props.value), ['smoking', 'sleep', 'fall', 'normal'])
  behaviorSelect.props.activate(['smoking', 'fall'])
  await initialBehaviorForm.settle()
  savedBehaviorConfig = plain(initialBehaviorForm.instance.submitForm())
  assert.deepEqual(savedBehaviorConfig.webConfig.labelFilterList.map(item => item.labelCode), ['person'])
  assert.deepEqual(savedBehaviorConfig.params, [
    { key: 'label', value: '' },
    { key: 'filter.attr.smoking.confidence.min', value: '0.70' },
    { key: 'filter.attr.fall.confidence.min', value: '0.70' }
  ])
  assert.deepEqual(savedBehaviorConfig.webConfig.metaDataParams.filter(param => param.key.startsWith('filter.attr.')).map(param => [param.key, param.defaultValue, param.level]), [
    ['filter.attr.smoking.confidence.min', '0.70', '2'],
    ['filter.attr.fall.confidence.min', '0.70', '2']
  ])
} finally { initialBehaviorForm.unmount() }

const reopenedBehaviorForm = await mountBehaviorFilter(jointAtomicList, savedBehaviorConfig, [{ key: 'filter.attr.smoking.confidence.min', defaultValue: '0.83' }])
try {
  const [behaviorSelect] = behaviorSelects(reopenedBehaviorForm)
  assert.deepEqual(plain(behaviorSelect.props.modelValue), ['smoking', 'fall'])
  assert.equal(reopenedBehaviorForm.instance.submitForm().params.find(param => param.key === 'filter.attr.smoking.confidence.min').value, '0.83')
  behaviorSelect.props.activate([])
  await reopenedBehaviorForm.settle()
  assert.equal(reopenedBehaviorForm.instance.submitForm().params.some(param => param.key.startsWith('filter.attr.')), false)
} finally { reopenedBehaviorForm.unmount() }

const sevenScores = [
  ...behaviorScores.slice(0, 3),
  { class_name: 'phone_call', nameCN: '打电话' },
  { class_name: 'phone_use', nameCN: '玩手机' },
  { class_name: 'climbing', nameCN: '攀爬' },
  behaviorScores[3]
]
const sevenAtomicList = [{ ...detector, behaviorScores: sevenScores }]
const sevenForm = await mountBehaviorFilter(sevenAtomicList, initialFilter)
let sevenConfig
try {
  const [behaviorSelect] = behaviorSelects(sevenForm)
  assert.deepEqual(sevenForm.all(node => node.type === 'el-option', behaviorSelect).map(node => node.props.value), sevenScores.map(score => score.class_name))
  behaviorSelect.props.activate(['phone_call', 'phone_use', 'climbing'])
  await sevenForm.settle()
  sevenConfig = plain(sevenForm.instance.submitForm())
  assert.deepEqual(sevenConfig.params.slice(1).map(({ key, value }) => [key, value]), [
    ['filter.attr.phone_call.confidence.min', '0.70'],
    ['filter.attr.phone_use.confidence.min', '0.70'],
    ['filter.attr.climbing.confidence.min', '0.70']
  ])
} finally { sevenForm.unmount() }
const sevenReopened = await mountBehaviorFilter(sevenAtomicList, sevenConfig, [{ key: 'filter.attr.phone_use.confidence.min', defaultValue: '0.80' }])
try {
  const [behaviorSelect] = behaviorSelects(sevenReopened)
  assert.deepEqual(plain(behaviorSelect.props.modelValue), ['phone_call', 'phone_use', 'climbing'])
  assert.equal(sevenReopened.instance.submitForm().params.find(param => param.key === 'filter.attr.phone_use.confidence.min').value, '0.80')
} finally { sevenReopened.unmount() }

const customScoreModel = [{ ...detector, behaviorScores: [
  { class_name: 'visitor-badge', nameCN: '访客证' },
  { class_name: 'Hands_Raised2', nameCN: '举手' },
  { class_name: 'bad.key', nameCN: 'Invalid key' },
  { class_name: 'person', nameCN: 'Detection label' }
] }]
const customFilter = {
  ...initialFilter,
  params: [
    { key: 'filter.attr.visitor-badge.confidence.min', value: '0.82' },
    { key: 'filter.attr.Hands_Raised2.confidence.min', value: '0.64' },
    { key: 'filter.attr.bad.key.confidence.min', value: '0.99' },
    { key: 'filter.attr.person.confidence.min', value: '0.99' }
  ]
}
const customReopened = await mountBehaviorFilter(customScoreModel, customFilter)
try {
  const [behaviorSelect] = behaviorSelects(customReopened)
  assert.deepEqual(customReopened.all(node => node.type === 'el-option', behaviorSelect).map(node => node.props.value), ['visitor-badge', 'Hands_Raised2'])
  assert.deepEqual(plain(behaviorSelect.props.modelValue), ['visitor-badge', 'Hands_Raised2'])
  const saved = plain(customReopened.instance.submitForm())
  assert.deepEqual(saved.params.slice(1), customFilter.params.slice(0, 2))
  assert.deepEqual(saved.webConfig.labelFilterList.map(item => item.labelCode), ['person'])
} finally { customReopened.unmount() }

const legacyFilterForm = await mountBehaviorFilter([detector], initialFilter)
try {
  assert.equal(behaviorSelects(legacyFilterForm).length, 0)
  assert.equal(legacyFilterForm.instance.submitForm().params.some(param => param.key.startsWith('filter.attr.')), false)
} finally { legacyFilterForm.unmount() }

const pictureFilterForm = await mountBehaviorFilter(jointAtomicList, initialFilter, [], 'PB_00002')
try {
  assert.equal(behaviorSelects(pictureFilterForm).length, 0)
} finally { pictureFilterForm.unmount() }

// Switch a real crowd-count template through the same panel and save paths
// used by the editor. Its scene threshold differs from the catalog default.
const resource = name => readFile(new URL('../../../data/resource/aiboxresource_x86/' + name, import.meta.url), 'utf8').then(JSON.parse)
const areaAction = (await resource('layout/actions.json')).find(action => action.id === 'BA_00005')
const crowd = await resource('algorithm_template/5_人员聚集_1759134672.json')
const areaNode = JSON.parse(crowd.algorithmProcessdata).find(node => node.actionId === areaAction.id)
const sceneFields = JSON.parse(crowd.algorithmMetadata).params
const vendorField = { key: 'vendor.extension', value: 'untouched', extra: ['preserved'] }
areaNode.configObject.vendorOptions = { edition: 'legacy' }
areaNode.configObject.params.push(vendorField)
areaNode.configObject.webConfig.metaDataParams.push(vendorField)
const fieldValue = (fields, key) => fields.find(field => field.key === key)?.value
const editArea = async (configObject, sceneParams, previous, next, edit) => {
  const panel = await mountComponent('views/gam/countManagement/arrangeDetail/flow/DynamicForm.vue', {
    props: { configObject, sceneParams, actionDetail: { ...areaAction, flowActionId: areaNode.flowActionId } },
    mocks: {
      './ConditionView.vue': empty, './TreeSelectMultiple.vue': empty, 'tree-transfer-vue3': empty,
      uuid: { v4: () => 'fixture-id' }, lodash: { default: lodash },
      '@element-plus/icons-vue': Object.fromEntries(['QuestionFilled', 'ArrowDown', 'ArrowRight', 'CirclePlus', 'CircleClose'].map(name => [name, empty.default]))
    }
  })
  try {
    const choose = (from, to) => panel.all(node => node.type === 'el-select' && node.props.modelValue === from)[0].props.activate(to)
    if (next) choose(previous, next)
    await panel.settle()
    if (edit) { edit(choose); await panel.settle() }
    return plain(panel.instance.submitForm())
  } finally { panel.unmount() }
}
const presence = await editArea(areaNode.configObject, sceneFields, 'target-limit', 'presence')
assert.equal(fieldValue(presence.params, 'areaAlarmType'), '5')
assert.deepEqual(presence.webConfig.metaDataParams, [vendorField], 'presence has no built-in channel fields')
assert.ok(presence.params.some(field => field.key === vendorField.key))
assert.deepEqual(presence.vendorOptions, areaNode.configObject.vendorOptions)
const threshold = 'param.areaLimitTargetCount'
const restored = await editArea(presence, [], 'presence', 'target-limit')
const restoredNode = { data: { actionId: 'BA_00005', configObject: restored } }
const restoredScene = mergeTaskParamSchemasByKey(getAreaRuleSceneFallbacks([restoredNode], []), collectMetaDataParams([restoredNode]))
const restoredThreshold = restoredScene.params.find(field => field.key === threshold)
assert.deepEqual(getAreaRuleSceneFallbacks([restoredNode], sceneFields), [], 'live scene settings take precedence')
assert.equal(fieldValue(restored.webConfig.metaDataParams, threshold), fieldValue(areaNode.configObject.webConfig.metaDataParams, threshold),
  'scene overrides must not change the original node descriptor')
assert.equal(restoredThreshold.value, fieldValue(sceneFields, threshold))
assert.equal(restoredThreshold.defaultValue, sceneFields.find(field => field.key === threshold).defaultValue)
assert.equal(restoredThreshold.name, sceneFields.find(field => field.key === threshold).name)

const switched = await editArea(areaNode.configObject, sceneFields, 'target-limit', 'tripwire',
  choose => { choose('101', '102'); choose('tripwire', 'presence') })
assert.ok(!switched.params.some(field => field.key === 'breakAreaType'), 'inactive direction cannot override the active break-area alias at runtime')
assert.equal(fieldValue(switched.params, 'detectBreakAreaType'), '0')
const wire = await editArea(switched, [], 'presence', 'tripwire')
assert.equal(fieldValue(wire.params, 'breakAreaType'), '102', 'a branch edit survives saving and reopening another rule')
assert.ok(!wire.params.some(field => field.key === 'detectBreakAreaType'))

const contaminated = plain(areaNode)
contaminated.configObject.params.find(field => field.key === 'areaAlarmType').value = '5'
contaminated.configObject.params.push({ key: 'detectBreakAreaType', value: '0' }, { key: 'breakAreaType', value: '102' })
const unopened = { id: 'saved', data: { actionId: areaAction.id, ...createNodeState(contaminated, areaAction, sceneFields) } }
assert.deepEqual(collectMetaDataParams([unopened]), [vendorField], 'saving an unopened node removes stale channel fields')
assert.ok(!collectFlowData([unopened], []).items[0].configObject.params.some(field => field.key === 'breakAreaType'))
assert.equal(fieldValue(contaminated.configObject.params, 'breakAreaType'), '102', 'loading does not mutate source templates')
const legacy = plain(areaNode.configObject)
legacy.params = [{ key: 'areaAlarmType', value: '6' }, { key: 'areaLimitTargetCount', value: '17' }, vendorField]
const savedLegacy = await editArea(legacy, [], null, null)
assert.equal(fieldValue(savedLegacy.params, 'areaAlarmType'), '6')
assert.equal(fieldValue(savedLegacy.params, 'areaLimitTargetCount'), '17')
assert.deepEqual(savedLegacy.webConfig.metaDataParams, [vendorField])
for (const rule of ['99', '1']) {
  // Type 1 without a recognized subtype and newer types must remain lossless.
  const unknown = plain(contaminated.configObject)
  unknown.params.find(field => field.key === 'areaAlarmType').value = rule
  assert.deepEqual(await editArea(unknown, [], null, null), unknown)
  const edited = await editArea(unknown, [], null, null, choose => choose('1', '2'))
  const expected = plain(unknown)
  expected.params.find(field => field.key === 'inputAreaType').value = '2'
  assert.deepEqual(edited, expected, 'updating the shared region preserves the entire protected configuration')
  assert.deepEqual(createNodeState({ ...areaNode, configObject: unknown }, areaAction).configObject, unknown)
}

console.log('Flow node state checks passed')
