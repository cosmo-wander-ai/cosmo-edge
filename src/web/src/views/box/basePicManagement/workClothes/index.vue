<template>
  <div class="people-management ui-admin-page">
    <header class="ui-page-heading"><h1>{{ t('nav.uniformLibrary') }}</h1></header>
    <div class="template-container">
      <!-- 左侧模板列表 -->
      <div class="template-list">
        <div class="list-header">
          <span class="title">{{ t('basePic.allWorkClothesLibs') }}</span>
          <el-icon @click="handleAdd">
            <Plus />
          </el-icon>
        </div>
        <div class="list-content">
          <div v-for="item in personLibList" :key="item.id" class="template-item" :class="{ active: currenPersonLib.id === item.id }" @click="handleSelectPersonLib(item)">
            <div class="item-name">{{ item.name }}</div>
            <div class="item-actions">
              <el-icon @click.stop="handleEdit(item)">
                <EditPen />
              </el-icon>
              <el-icon style="color:var(--danger-color);" @click.stop="handleDelete(item)">
                <Delete />
              </el-icon>
            </div>
          </div>
        </div>
      </div>

      <!-- 右侧编辑区域 -->
      <div class="template-body">
        <div class="search-result-body">
          <div class="search-result-header">
            <div class="header-left">
              <span class="title">{{ t('basePic.workClothesList') }}
                <span class="title-tip">{{ t('basePic.workClothesCaptureTip') }}</span>
              </span>
              <span class="template-num">{{ t('basePic.workClothesCount', { n: pageData.total }) }}</span>
            </div>
            <div class="header-right">
              <div class="operation-tools">
                <el-button type="primary" @click="handleCaptureAdd" size="small" :disabled="personLibList.length === 0" style="padding: 8px 16px;">{{ t('basePic.captureAdd') }}</el-button>
                <el-button type="primary" @click="handleManualAdd" class="ui-secondary-button" size="small" :disabled="personLibList.length === 0" style="padding: 8px 16px;">{{ t('basePic.manualAdd') }}</el-button>
                <el-button type="primary" @click="handleBatchRemove" size="small" :disabled="multipleSelections.length === 0" style="padding: 8px 16px;" class="ui-secondary-button">{{ t('action.bulkDelete') }}</el-button>
                <el-button type="primary" @click="handleClear" size="small" :disabled="tableData.length === 0" style="padding: 8px 16px;" class="ui-secondary-button">{{ t('basePic.clear') }}</el-button>
              </div>
            </div>
          </div>
          <div class="search-result-container">
            <template v-if="tableData.length">
              <el-card v-for="item in tableData" :key="item.id" class="grid-item" :class="{'grid-item-selected': multipleSelections.includes(item.id)}">
                <div class="grid-checkbox">
                  <el-checkbox :value="multipleSelections.includes(item.id)" @change="checked => handleGridSelect(checked, item)"></el-checkbox>
                </div>
                <div class="grid-content">
                  <el-image :src="item.pictureUrl" fit="contain" class="grid-image" @click="proxy.$imgView([item.pictureUrl])"></el-image>
                  <div class="grid-actions">
                    <div class="operation-tools">
                      <el-button link class="danger-text ui-action ui-action-delete" @click="handleDeleteWorkCloth([item.id])">{{ t('action.delete') }}</el-button>
                    </div>
                  </div>
                </div>
              </el-card>
            </template>
            <div v-else class="empty-block">
              <el-empty :description="t('common.noData')"></el-empty>
            </div>
          </div>

          <div class="pagination-container">
            <el-pagination @size-change="handleSizeChange" @current-change="handleCurrentChange" :current-page="pageData.pageNum" :page-sizes="[10, 20, 50, 100]" :page-size="pageData.pageSize" :total="pageData.total" layout="total, sizes, prev, pager, next, jumper">
            </el-pagination>
          </div>
        </div>
      </div>
    </div>

    <el-dialog :title="faceDialogTitle" v-model="faceDialogVisible" center width="450px" class="ui-admin-dialog">
      <el-form :model="personFormData" :rules="personFormRules" ref="personFormRef" :label-width="currentLocale === 'en-US' ? '160px' : '100px'" label-position="right">
        <el-form-item :label="t('basePic.workClothesLibName')" prop="name">
          <el-input v-model.trim="personFormData.name" class="form-content" size="small" autocomplete="off" />
        </el-form-item>
        <el-form-item :label="t('basePic.threshold')" prop="threshold">
          <template #label>
            <span style="display:inline-block;">
              {{ t('basePic.threshold') }}
              <el-tooltip effect="dark" :content="t('basePic.thresholdRange', { n: 70 })" placement="top">
                <el-icon>
                  <QuestionFilled />
                </el-icon>
              </el-tooltip>
            </span>
          </template>
          <el-input v-model="personFormData.threshold" class="form-content" size="small" autocomplete="off" @input="(e)=>handleInput(e, 'threshold')" />
        </el-form-item>
      </el-form>
      <template #footer>
        <span class="dialog-footer">
          <el-button @click="faceDialogVisible = false" size="small">{{ t('action.cancel') }}</el-button>
          <el-button type="primary" @click="handleAddFaceSubmit" size="small">{{ t('action.save') }}</el-button>
        </span>
      </template>
    </el-dialog>

    <InfoCreate :title="infoCreateTitle" v-model:visible="infoCreateVisible" :data="addPeopleDialogInfomation" :personLibId="currenPersonLib.id" @updateLib="updateLib"></InfoCreate>
    <Capture v-model:visible="captureVisible" library-type="workClothes" :library-id="currenPersonLib.id" @updateCapture="updateCapture"></Capture>
  </div>
</template>

<script setup>
import { ref, reactive, onMounted, watch, getCurrentInstance } from 'vue'
import { Plus, EditPen, Delete, QuestionFilled } from '@element-plus/icons-vue'
import TopBar from '@/components/TopBar.vue'
import InfoCreate from './components/infoCreate.vue'
import Capture from '../components/Capture.vue'
import { t, currentLocale } from '@/i18n'

// 定义组件名称
defineOptions({
  name: 'PeopleManagement'
})

const { proxy } = getCurrentInstance()

// Refs
const personFormRef = ref(null)

// Reactive data

const topBarData = reactive({
  formList: [
    {
      labelI18nKey: 'basePic.personName',
      type: 'text',
      model: 'name'
    },
    {
      labelI18nKey: 'basePic.personCode',
      type: 'text',
      model: 'code'
    }
  ]
})

const personFormData = reactive({
  name: '',
  threshold: 70
})

const personFormRules = reactive({
  name: [
    { required: true, message: t('basePic.enterLibName', { name: t('basePic.workClothesLibName') }), trigger: 'blur' },
    { max: 32, message: t('basePic.lengthLimit'), trigger: 'blur' }
  ],
  threshold: [
    { required: true, message: t('basePic.enterThreshold'), trigger: 'blur' },
    {
      validator: (rule, value, callback) => {
        const num = parseFloat(value)
        if (isNaN(num) || num < 0 || num > 100) {
          callback(new Error(t('basePic.thresholdRangeError')))
        } else {
          callback()
        }
      },
      trigger: 'blur'
    }
  ]
})

const personLibList = ref([])
const pageData = reactive({
  pageNum: 1,
  pageSize: 10,
  total: 0
})

const multipleSelections = ref([])
const tableData = ref([])
const faceDialogVisible = ref(false)
const faceDialogTitle = ref('')
const isEditLib = ref(false)
const currenPersonLib = ref({}) // 右侧显示的工服库
const personLibIdList = ref([])
const infoCreateTitle = ref('')
const addPeopleDialogVisible = ref(false)
const addPeopleDialogInfomation = ref({})
const infoCreateVisible = ref(false)
const captureVisible = ref(false)

// Watch
watch(
  () => currenPersonLib.value.id,
  (newVal) => {
    if (newVal) {
      queryPersonPictures()
    }
  },
  { immediate: true }
)

// Methods
function queryPersonLibInfo() {
  const params = {
    pageNum: 1,
    pageSize: 1000
  }
  return proxy.$API.queryPersonLibInfo(params).then((res) => {
    const { resData } = res
    personLibList.value = resData.personLibList || []
    if (Object.keys(currenPersonLib.value).length === 0) {
      currenPersonLib.value =
        personLibList.value.length > 0 ? personLibList.value[0] : {}
    }
    return personLibList.value
  })
}

function queryPersonPictures() {
  const params = {
    personLibIdList: [currenPersonLib.value.id],
    pageNum: pageData.pageNum,
    pageSize: pageData.pageSize,
    personLibType: 1
  }
  proxy.$API.queryPersonPictures(params).then((res) => {
    const { resData } = res
    tableData.value = resData?.personList || []
    pageData.total = resData.totalCount
  })
}

function handleSelectPersonLib(item) {
  currenPersonLib.value = item
}

// 添加
function handleAdd() {
  if (personLibList.value.length >= 100) {
    return proxy.$message.warning(t('basePic.workClothesLibLimitWarning'))
  }
  personFormRef.value && personFormRef.value.resetFields()
  personFormData.name = ''
  personFormData.threshold = 70
  faceDialogTitle.value = t('basePic.addWorkClothesLib')
  isEditLib.value = false
  faceDialogVisible.value = true
}

function handleInput(val, key) {
  // 使用正则表达式替换非数字字符
  if (!val) return
  personFormData[key] = val.replace(/[^\d]/g, '')
}

function handleAddFaceSubmit() {
  personFormRef.value.validate((valid) => {
    if (valid) {
      const params = {
        personLib: {
          maxFaceNumber: 1000,
          name: personFormData.name,
          threshold: Number(personFormData.threshold),
          type: 1
        },
        personLibOperation: 1
      }
      if (isEditLib.value) {
        params.personLib.id = personFormData.id
        params.personLibOperation = 2
      }
      proxy.$API.modifyPersonLib(params).then(() => {
        proxy.$message.success(t('common.operationSucceeded'))
        queryPersonLibInfo()
        faceDialogVisible.value = false
      })
    }
  })
}

function handleDeleteWorkCloth(ids) {
  proxy
    .$confirm(t('validate.deleteConfirm'), t('common.notice'), {
      type: 'warning'
    })
    .then(() => {
      const params = {
        personIdList: ids
      }
      proxy.$API.deleteLibPerson(params).then(() => {
        proxy.$message.success(t('common.operationSucceeded'))
        multipleSelections.value = []
        queryPersonPictures()
        queryPersonLibInfo()  // 同步刷新左侧工服库列表，更新 personNumber
      })
    })
}

function handleCaptureAdd() {
  captureVisible.value = true
}

function handleManualAdd() {
  addPeopleDialogInfomation.value = {
    personLibId: currenPersonLib.value.id
  }
  infoCreateVisible.value = true
}

function updateLib() {
  infoCreateVisible.value = false
  queryPersonPictures()
}

function updateCapture() {
  captureVisible.value = false
  queryPersonPictures()
}

// 删除
function handleDelete(item) {
  if (item.personNumber) {
    proxy.$confirm(t('basePic.workClothesLibHasItems'), t('common.notice'), {
      type: 'warning'
    })
  } else {
    proxy
      .$confirm(t('basePic.deleteWorkClothesLib'), t('common.notice'), {
        type: 'warning'
      })
      .then(() => {
        const params = {
          personLibIdList: [item.id]
        }
        proxy.$API.deletePersonLib(params).then(() => {
          proxy.$message.success(t('common.operationSucceeded'))
          queryPersonLibInfo().then(() => {
            // 删除后选中第一个工服库
            if (personLibList.value.length > 0) {
              currenPersonLib.value = personLibList.value[0]
            } else {
              currenPersonLib.value = {}
            }
          })
        })
      })
  }
}

function handleBatchRemove() {
  handleDeleteWorkCloth(multipleSelections.value)
}

// 清空
function handleClear() {
  proxy
    .$confirm(t('basePic.clearWorkClothesConfirm'), t('common.notice'), {
      type: 'warning'
    })
    .then(() => {
      const params = {
        personLibId: currenPersonLib.value.id,
        removeAll: 1
      }
      proxy.$API.deleteLibPerson(params).then(() => {
        proxy.$message.success(t('common.operationSucceeded'))
        queryPersonPictures()
        queryPersonLibInfo()  // 同步刷新左侧工服库列表，更新 personNumber
      })
    })
}

// 编辑
function handleEdit(item) {
  personFormRef.value && personFormRef.value.resetFields()
  faceDialogTitle.value = t('basePic.editWorkClothesLib')
  isEditLib.value = true
  personFormData.id = item.id
  personFormData.name = item.name
  personFormData.threshold = item.threshold
  faceDialogVisible.value = true
}

function handleGridSelect(checked, item) {
  if (checked) {
    multipleSelections.value.push(item.id)
  } else {
    const index = multipleSelections.value.indexOf(item.id)
    if (index !== -1) {
      multipleSelections.value.splice(index, 1)
    }
  }
}

// 分页大小改变
function handleSizeChange(val) {
  pageData.pageSize = val
  queryPersonPictures()
}

// 页码改变
function handleCurrentChange(val) {
  pageData.pageNum = val
  queryPersonPictures()
}

// Lifecycle
onMounted(() => {
  queryPersonLibInfo()
})
</script>

<style lang="scss" scoped>
@use "../library-layout.scss" as library;

@include library.library-layout;

@include library.refined-library;
</style>
