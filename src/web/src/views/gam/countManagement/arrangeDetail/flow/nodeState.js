import { separateInactiveAreaRuleFields } from './areaRuleCompatibility.js'

// Keep persisted fields and action templates separate from the editable config.
// Config is JSON data; detach it from imported templates and other node instances.
export const createEmptyNodeConfig = () => ({
  webConfig: { labelList: [], labelFilterList: [], metaDataParams: [], atomic: {} },
  params: []
})

const pictureMatchKeys = new Set(['param.faceSet', 'param.workClothesSet', 'param.limitScore', 'pair.threshold'])

// Deliberate node edits must also update scene defaults, which take precedence
// over node parameters during image execution. Preserve ownership and labels.
export const updatePictureMatchDefaults = (params, changed) => {
  const source = Array.isArray(params) ? params : []
  if (!pictureMatchKeys.has(changed?.key)) return source
  const value = String(changed.value ?? changed.defaultValue ?? '')
  if (!source.some(param => param.key === changed.key)) {
    const { position, ...descriptor } = changed
    return [...source, { ...descriptor, value, defaultValue: value }]
  }
  return source.map(param => param.key === changed.key ? { ...param, value, defaultValue: value } : param)
}

export const isPairPictureWorkflow = process => {
  try {
    const nodes = typeof process === 'string' ? JSON.parse(process) : process
    return Array.isArray(nodes) && nodes.some(node => node.actionId === 'PB_00007')
  } catch { return false }
}

// Read the actual graph, including old persisted metadata with both library fields.
// Keep both bindings when separate match nodes genuinely use both library kinds.
export const filterPictureLibraryParams = (params, process) => {
  let graph = process
  try { if (typeof graph === 'string') graph = JSON.parse(graph) } catch { return params }
  if (!Array.isArray(graph)) return params
  const matches = graph.filter(node => node.actionId === 'PB_00006')
  if (!matches.length && graph.some(node => node.actionId === 'PB_00007')) return params.filter(p => !['param.faceSet', 'param.workClothesSet', 'param.limitScore'].includes(p.key))
  if (!matches.length) return params
  const active = new Set(matches.map(node =>
    node.configObject?.params?.find(p => p.key === 'match.libraryType')?.value === 'body'
      ? 'param.workClothesSet' : 'param.faceSet'))
  return params.filter(p => !['param.faceSet', 'param.workClothesSet'].includes(p.key) || active.has(p.key))
}

export const collectNodeMetadata = nodes => {
  const actionId = node => node.data?.actionId || node.data?.actionDetail?.actionId || node.data?.actionDetail?.id
  const ownedKeys = new Set(nodes.filter(node => actionId(node) === 'PB_00006')
    .flatMap(node => node.data?.configObject?.webConfig?.metaDataParams || [])
    .map(param => param.key))
  return nodes.flatMap(node => {
    const metadata = node.data?.configObject?.webConfig?.metaDataParams
    if (!Array.isArray(metadata)) return []
    // Older converted templates left comparison descriptors on the extraction
    // node. The dedicated match node now owns these descriptors.
    const applicable = actionId(node) === 'PB_00006' && Array.isArray(node.data?.configObject?.params)
      ? filterPictureLibraryParams(metadata, [{ actionId: 'PB_00006', configObject: node.data.configObject }]) : metadata
    return applicable.filter(param => !(ownedKeys.has(param.key) && actionId(node) === 'PA_00005' && pictureMatchKeys.has(param.key)))
      .map(param => ({ ...param }))
  })
}

// Reapply a retired scene override only after its branch becomes active again.
// The usual scene merge keeps current overrides and checks the original node schemas.
export const getAreaRuleSceneFallbacks = (nodes, existing) => {
  const present = new Set(existing.map(field => field.key))
  const fallbacks = []
  for (const { data } of nodes) {
    if (data?.actionId !== 'BA_00005') continue
    const web = data.configObject?.webConfig
    const history = web?.inactiveAreaRule?.sceneParams
    if (!Array.isArray(history) || !Array.isArray(web.metaDataParams)) continue
    const active = new Set(web.metaDataParams.map(field => field.key))
    for (const field of history) {
      if (active.has(field.key) && !present.has(field.key)) {
        present.add(field.key)
        fallbacks.push(field)
      }
    }
  }
  return fallbacks
}

export const createNodeState = (flowItem = {}, action = {}, sceneParams = []) => {
  const { configObject, ...flowData } = flowItem
  const { configObject: unusedConfig, ...actionDetail } = action
  let config = configObject == null ? createEmptyNodeConfig() : JSON.parse(JSON.stringify(configObject))
  // Re-saving a flow also repairs previously saved nodes that were never opened.
  if (flowData.actionId === 'BA_00005' && typeof actionDetail.inputParamConfig === 'string') {
    let definitions
    try { definitions = JSON.parse(actionDetail.inputParamConfig) } catch { /* Preserve an unreadable catalog. */ }
    if (Array.isArray(definitions)) config = separateInactiveAreaRuleFields(config, definitions, sceneParams)
  }
  return { flowData, actionDetail, configObject: config }
}

export const parseFlowArray = value => {
  if (Array.isArray(value)) return value
  if (typeof value !== 'string' || !value.trim()) return []
  try {
    const items = JSON.parse(value)
    return Array.isArray(items) ? items : []
  } catch { return [] }
}

// Duplicate IDs historically use the first schema and save name, but the
// scene canvas displays the last catalog label.
export const indexFlowActions = actions => {
  const index = new Map()
  for (const action of Array.isArray(actions) ? actions : []) {
    const first = index.get(action.id)?.first ?? action
    index.set(action.id, { first, displayName: action.actionName })
  }
  return index
}

const withActionParams = (item, action, branchConfig) => {
  if (item.actionId === 'BA_90002') return { ...item, inputParamConfig: branchConfig }
  return action ? { ...item, inputParamConfig: action.inputParamConfig } : item
}

export const prepareFlowNodes = (items, actions, { branchConfig, defaultLabel, scene }) =>
  items.map(item => {
    const { actionId, flowActionId, remark } = item
    const entry = actions.get(actionId)
    const actionName = (scene && entry?.displayName) || item.actionName
    const flowItem = withActionParams(item, entry?.first, branchConfig)
    return {
      id: String(flowActionId),
      type: 'customForm',
      position: { x: 0, y: 0 },
      data: {
        label: actionName || defaultLabel,
        actionId, actionName, description: remark,
        ...(scene && { stage: scene.getStage(actionId), templateVersion: scene.templateVersion }),
        ...createNodeState(flowItem, {
          actionId, actionName, flowActionId, remark, inputParamConfig: flowItem.inputParamConfig
        }, scene?.params)
      }
    }
  })

export const createInsertedNode = (action, items, { id, source, position, branchConfig, defaultLabel, scene }) => {
  const actionId = action.id ?? action.actionId ?? ''
  const actionName = action.actionName ?? action.name ?? ''
  const template = items.find(item => item.actionId === actionId)
  const flowActionId = String(id)
  const flowItem = withActionParams({
    ...template, actionId, actionName, flowActionId, preFlowActionId: String(source || '-1'),
    remark: action.description ?? action.remark ?? ''
  }, action, branchConfig)
  if (!template) flowItem.inputParamConfig ??= ''
  return {
    id, type: 'customForm', position,
    data: {
      label: actionName || defaultLabel,
      actionId, actionName, actionType: action.actionType,
      description: scene ? action.description : action.description ?? action.remark,
      ...(scene && { stage: scene.getStage(actionId) }),
      ...createNodeState(flowItem, {
        ...action, id: actionId, actionId, actionName, flowActionId, inputParamConfig: flowItem.inputParamConfig
      }, scene?.params)
    }
  }
}

export const updateNodeConfig = (nodes, nodeId, configObject) => {
  if (!nodeId || !configObject) return nodes
  return nodes.map((node) => String(node.id) === String(nodeId)
    ? { ...node, data: { ...node.data, configObject } }
    : node)
}

export const updateAtomicList = (list, payload = {}) => {
  const { position, atomicCode, atomicName, labelList, behaviorScores } = payload
  if (!position) return list
  const source = list || []
  const index = source.findIndex((atomic) => String(atomic.position) === String(position))
  const entry = {
    position: String(position),
    atomicCode: atomicCode || '',
    atomicName: atomicName || '',
    labelList: Array.isArray(labelList) ? labelList : []
  }
  if (behaviorScores?.length) entry.behaviorScores = behaviorScores
  return index < 0
    ? [...source, entry]
    : source.map((atomic, current) => current === index ? entry : atomic)
}

// Older saved scenes have the model binding but no behavior score metadata.
export const attachBehaviorScores = (atomics, models) => {
  const scores = new Map(models.filter(model => model.behaviorScores?.length)
    .map(model => [String(model.atomicCode), model.behaviorScores]))
  return atomics.map(atomic => scores.has(String(atomic.atomicCode))
    ? { ...atomic, behaviorScores: scores.get(String(atomic.atomicCode)) }
    : atomic)
}

const isActionNode = node =>
  node.type !== 'start' && node.type !== 'end' && node.type !== 'stageGroup' && !node.data?.isStageGroup

// Both editor canvases share collection; retain picture comparison ownership
// and library-type filtering when collecting the canonical graph state.
export const collectMetaDataParams = nodes => collectNodeMetadata(nodes.filter(isActionNode))

export const collectFlowData = (nodes, edges) => {
  const incoming = new Map()
  edges.forEach(edge => { if (edge.target) incoming.set(edge.target, edge.source) })
  const atomicCollected = []
  const items = nodes.filter(isActionNode).map(node => {
    const flowActionId = String(node.id)
    const predecessor = incoming.get(node.id)
    const configObject = node.data?.configObject ?? createEmptyNodeConfig()
    const atomic = configObject.webConfig?.atomic
    if (atomic && (atomic.position || atomic.labelList)) {
      atomicCollected.push({
        ...atomic,
        position: atomic.position || flowActionId,
        atomicCode: atomic.atomicCode || '',
        atomicName: atomic.atomicName || '',
        labelList: atomic.labelList || []
      })
    }
    // Preserve extension and i18n sidecar fields; current edits take precedence.
    return {
      ...(node.data?.flowData || {}),
      actionId: node.data?.actionId || '',
      actionName: node.data?.actionName || '',
      remark: node.data?.description || '',
      flowActionId,
      preFlowActionId: !predecessor || predecessor === 'start' ? '-1' : String(predecessor),
      configObject
    }
  })
  return { items, atomicCollected }
}
