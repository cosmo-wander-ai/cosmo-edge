<template>
  <div class="ui-admin-page">
    <header class="ui-page-heading"><h1>{{ t('users.title') }}</h1></header>
    <div class="table-container">
      <div class="table-header">
        <el-input v-model="search" clearable :placeholder="t('users.search')" style="max-width: 280px" />
        <el-button type="primary" @click="openEditor()">{{ t('users.add') }}</el-button>
      </div>
      <el-table :data="filtered" v-loading="loading">
        <el-table-column prop="account" :label="t('users.account')" />
        <el-table-column prop="name" :label="t('users.name')" />
        <el-table-column :label="t('users.role')"><template #default="{row}"><el-tag>{{ role(row) }}</el-tag></template></el-table-column>
        <el-table-column :label="t('users.pages')"><template #default="{row}">{{ row.account === 'admin' ? t('common.all') : row.pages.length }}</template></el-table-column>
        <el-table-column :label="t('users.channels')"><template #default="{row}">{{ row.account === 'admin' ? t('common.all') : row.channels.length }}</template></el-table-column>
        <el-table-column :label="t('field.actions')" min-width="145"><template #default="{row}">
          <el-button link type="primary" @click="openEditor(row,true)">{{ t('users.view') }}</el-button>
          <template v-if="row.account !== 'admin'">
            <el-button link type="primary" @click="openEditor(row)">{{ t('action.edit') }}</el-button>
            <el-button link type="danger" @click="remove(row)">{{ t('action.delete') }}</el-button>
          </template>
        </template></el-table-column>
      </el-table>
    </div>
    <el-dialog v-model="visible" :title="t(readonly ? 'users.view' : creating ? 'users.add' : 'users.edit')" class="ui-admin-dialog" width="min(640px, 95vw)">
      <el-form label-position="top" :disabled="readonly || saving" @submit.prevent="save">
        <el-form-item :label="t('users.account')"><el-input v-model.trim="form.account" :disabled="!creating" maxlength="32" /></el-form-item>
        <el-form-item :label="t('users.name')"><el-input v-model.trim="form.name" maxlength="30" /></el-form-item>
        <el-form-item v-if="!readonly" :label="t(creating ? 'users.password' : 'users.reset')"><el-input v-model="password" type="password" show-password autocomplete="new-password" /></el-form-item>
        <el-alert v-if="form.account === 'admin'" :closable="false" :title="t('users.full')" />
        <template v-else>
          <el-form-item :label="t('users.pages')"><el-checkbox-group v-model="form.pages"><el-checkbox v-for="item in ordinaryPages" :key="item.index" :label="item.index">{{ t(item.titleKey) }}</el-checkbox></el-checkbox-group></el-form-item>
          <el-form-item :label="t('users.events')"><el-checkbox-group v-model="form.pages"><el-checkbox v-for="item in eventPages" :key="item.index" :label="item.index">{{ t(item.titleKey) }}</el-checkbox></el-checkbox-group></el-form-item>
          <el-form-item :label="t('users.channels')"><el-select v-model="form.channels" multiple filterable style="width:100%"><el-option v-for="c in channels" :key="c.videoChannelId" :value="c.videoChannelId" :label="c.channelName" /></el-select></el-form-item>
        </template>
      </el-form>
      <template #footer><el-button @click="visible=false">{{ t('action.cancel') }}</el-button><el-button v-if="!readonly" type="primary" :loading="saving" @click="save">{{ t('action.save') }}</el-button></template>
    </el-dialog>
  </div>
</template>
<script setup>
import { ref, computed, onMounted, getCurrentInstance } from 'vue'
import { ElMessage, ElMessageBox } from 'element-plus'
import md5 from 'js-md5'
import { t } from '@/i18n'
import { accountRequest, pageOptions } from '@/utils/accountAccess'
const { proxy } = getCurrentInstance()
const users = ref([]), channels = ref([]), search = ref(''), loading = ref(false)
const form = ref({}), password = ref(''), visible = ref(false), readonly = ref(false), creating = ref(false), saving = ref(false)
const eventPages = pageOptions.filter(p => p.index.startsWith('/eventQuery/'))
const ordinaryPages = pageOptions.filter(p => !eventPages.includes(p))
const filtered = computed(() => users.value.filter(u => (u.account + ' ' + u.name).toLowerCase().includes(search.value.trim().toLowerCase())))
const role = user => t(user.account === 'admin' ? 'users.admin' : 'users.normal')
async function reload() {
  loading.value = true
  try {
    users.value = (await accountRequest('list')).resData
    channels.value = (await proxy.$API.getChannelList({pageNum:1,pageSize:2147483647})).resData.rows
  } finally { loading.value = false }
}
function openEditor(row, view=false) {
  readonly.value=view
  creating.value=!row
  form.value=row ? {...row, pages:[...row.pages], channels:[...row.channels]} : {account:'',name:'',pages:[],channels:[]}
  password.value=''
  visible.value=true
}
async function save() {
  if (saving.value) return
  if (!/^[a-zA-Z0-9_]{1,32}$/.test(form.value.account) || !form.value.name || (creating.value && !password.value)) return ElMessage.warning(t('users.invalid'))
  saving.value=true
  try {
    await accountRequest(creating.value?'create':'update',{...form.value,pwd:password.value ? md5(password.value):''})
    visible.value=false
    await reload()
  } finally {saving.value=false; password.value=''}
}
async function remove(row) {
  try { await ElMessageBox.confirm(t('users.confirmDelete',{name:row.name}), t('action.delete'),{type:'warning'}) } catch {return}
  await accountRequest('delete',{account:row.account})
  await reload()
}
onMounted(reload)
</script>
