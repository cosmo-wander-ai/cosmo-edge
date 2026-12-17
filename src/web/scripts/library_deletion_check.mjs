import assert from 'node:assert/strict'
import { mountComponent } from './helpers/mount_behavior_component.mjs'

for (const [page, kind, field] of [['workClothes', 'Person', 'person'], ['item', 'Things', 'things']]) {
  const stub = { default: { render: () => null } }
  const messages = []
  let libraryQueries = 0
  let failures = [{ id: 'entry' }]
  const view = await mountComponent(`views/box/basePicManagement/${page}/index.vue`, {
    mocks: {
      '@/components/TopBar.vue': stub, './components/infoCreate.vue': stub, '../components/Capture.vue': stub,
      '@element-plus/icons-vue': { Plus: 'Plus', EditPen: 'EditPen', Delete: 'Delete', QuestionFilled: 'QuestionFilled' }
    },
    api: {
      async [`query${kind}LibInfo`]() {
        libraryQueries++
        return { resData: { [`${field}LibList`]: [{ id: 'library', name: 'Bound library' }] } }
      },
      async [`query${kind}Pictures`]() {
        return { resData: { [`${field}List`]: [{ id: 'entry' }], totalCount: 1 } }
      },
      async [`delete${kind}Lib`]() {
        return { resCode: 1, resData: { [`failed${kind}LibList`]: [{ resMsg: 'api.error.LibraryInUse' }] } }
      },
      async [`deleteLib${kind}`]() { return { resCode: 1, failedList: failures } }
    },
    message: { error: text => messages.push(['error', text]), success: text => messages.push(['success', text]) }
  })
  try {
    view.instance.$.appContext.config.globalProperties.$confirm = async () => true
    const actions = view.all(node => node.props.class === 'item-actions')[0]
    view.all(node => node.props.onClick, actions).at(-1).props.onClick({ stopPropagation() {} })
    await view.settle()
    assert.deepEqual(messages.splice(0), [['error', 'api.error.LibraryInUse']])
    assert.equal(libraryQueries, 1, 'a refused deletion must not reset the selected library')

    const deleteEntry = () => view.all(node => node.props.class?.includes('ui-action-delete'))[0].props.onClick()
    deleteEntry()
    await view.settle()
    assert.deepEqual(messages.splice(0), [['error', 'validate.deleteFailed']])
    failures = []
    deleteEntry()
    await view.settle()
    assert.deepEqual(messages, [['success', 'common.operationSucceeded']])
  } finally { view.unmount() }
}
