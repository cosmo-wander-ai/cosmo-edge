import { shallowRef } from 'vue'
import { request } from './request'
import menu from '@/views/main/menu'

export const managementPath = '/systemManagement/users'
export const profile = shallowRef(null)
export const pageOptions = menu.flatMap(group => group.children || [group])
  .filter(item => !item.hidden && item.index !== managementPath)

export function accountRequest(action, data = {}) {
  return request({ method: 'post', url: '/gtw/cwai/users/' + action, data })
}

let loadedToken
export async function loadProfile(token) {
  if (loadedToken === token && profile.value) return
  const { resData } = await accountRequest('me')
  if (localStorage.getItem('token') !== token) throw new Error('Session changed')
  loadedToken = token
  profile.value = resData
}

const parents = {
  '/gam/arrangeDetail': '/gam/countManagement',
  '/gam/modelConfig': '/gam/atomicModel',
  '/gam/taskManager/taskmanagement': '/videoAccess',
  '/gam/taskManager/realEditingTask': '/videoAccess'
}
export function canVisit(path) {
  return profile.value?.account === 'admin' || (path !== managementPath &&
    profile.value?.pages.includes(parents[path] || path))
}
