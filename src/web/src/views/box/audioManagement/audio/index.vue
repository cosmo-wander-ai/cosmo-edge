<template>
  <div class="ui-admin-page">
    <header class="ui-page-heading"><h1>{{ t('nav.audioManagement') }}</h1></header>
    <LocalAudioOutSettings ref="outputSettings" :file-label="resolveAudioName" @saved-file="setOutputFile" />
    <TopBar ref="topBarRef" :dataSouce="topBarData" :formData="formData" :labelWidth="60" @search="searchList" />

    <div class="table-container">
      <div class="table-header">
        <div>{{ t('boxOther.audioList') }}</div>
        <div class="table-tools">
          <el-button v-if="runMode  != 1" type="primary" size="small" @click="handleAdd">{{ t('action.add') }}</el-button>
          <el-button v-if="runMode  != 1" type="primary" size="small" @click="deleteAudio(multipleSelections)" :disabled="multipleSelections.length === 0" class="ui-secondary-button">{{ t('action.bulkDelete') }}</el-button>
        </div>
      </div>

      <el-table ref="multipleTable" style="width: 100%" :data="tableData" @selection-change="handleSelectionChange">
        <el-table-column type="selection" width="55px" :selectable="selectable"></el-table-column>
        <el-table-column :label="t('field.no')" width="80">
          <template #default="scope">
            <span>{{((pageData.pageNum-1)*pageData.pageSize)+scope.$index+1}}</span>
          </template>
        </el-table-column>
        <el-table-column show-overflow-tooltip :label="t('boxOther.audioName')">
          <template #default="scope">
            <span>{{ resolveAudioName(scope.row) }}</span>
          </template>
        </el-table-column>
        <el-table-column :label="t('field.updateTime')">
          <template #default="scope">
            <span>{{ formatDate(scope.row.timestamp) }}</span>
          </template>
        </el-table-column>
        <el-table-column width="280" :label="t('field.actions')">
          <template #default="scope">
            <div class="operation-tools">
              <el-button link class="span-right10 primary-text ui-action ui-action-play" @click="playAudio(scope.row)">{{ t('localAudioOut.browserPreview') }}</el-button>
              <el-button link class="span-right10 primary-text ui-action ui-action-download" @click="downloadAudio(scope.row)">{{ t('action.download') }}</el-button>
              <el-button v-if="runMode != 1" link class="span-right10 danger-text ui-action ui-action-delete"
                @click="deleteAudio([scope.row.fileId])" :disabled="!selectable(scope.row)"
                :title="scope.row.fileId !== defaultAudioId && scope.row.fileId === outputFileId ? t('localAudioOut.reasons.localAudioFileInUse') : undefined">{{ t('action.delete') }}</el-button>
            </div>
          </template>
        </el-table-column>
      </el-table>
      <!-- 分页 -->
      <div class="pagination-container">
        <el-pagination  @current-change="handleCurrentChange" :page-sizes="[10, 20, 50]" @size-change="handleSizeChange" :current-page="pageData.pageNum" :page-size="pageData.pageSize" :total="pageData.total" layout="total, sizes, prev, pager, next, jumper"></el-pagination>
      </div>
    </div>

    <el-dialog :title="t('boxOther.addAudio')" v-model="addDialogVisible" class="dialogtype ui-admin-dialog" center width="500px" @close="closeAdd">
      <div v-if="addDialogVisible">
        <el-form>
          <el-form-item :label="t('boxOther.audioFile') + localeColon">
            <el-upload ref="audioRef" class="form-upload" action="#" :auto-upload="false" :show-file-list="false" :on-change="handleChange" :accept="'.mp3,.wav'">
              <el-input :value="fileNameString" :placeholder="t('boxOther.selectFile')" size="small" readonly class="el-input"></el-input>
              <el-button type="primary" size="small" class="preview-btn ui-secondary-button">{{ t('boxOther.browse') }}</el-button>
              <template #tip>
                <div class="el-upload__tip">
                  <el-icon class="warning-icon"><WarningFilled /></el-icon>
                  {{ t('boxOther.audioUploadTip') }}
                </div>
              </template>
            </el-upload>
          </el-form-item>
          <div v-if="uploadError" class="audio-upload-error" role="alert">{{ uploadError }}</div>
        </el-form>
      </div>
      <template #footer>
        <span class="dialog-footer">
          <el-button size="small" @click="addDialogVisible = false">{{ t('action.cancel') }}</el-button>
          <el-button type="primary" size="small" @click="saveAudio">{{ t('action.save') }}</el-button>
        </span>
      </template>
    </el-dialog>

    <audio ref="audio"></audio>
  </div>
</template>

<script setup>
import { ref, reactive, computed, onMounted, onBeforeUnmount, getCurrentInstance } from 'vue'
import { WarningFilled } from '@element-plus/icons-vue'
import TopBar from '@/components/TopBar.vue'
import LocalAudioOutSettings from './LocalAudioOutSettings.vue'
import moment from 'moment'
import { t, localeColon, currentLocale, translateApiMessage } from '@/i18n'
import { uploadFileInChunks, UploadPurpose } from '@/utils/chunkUpload'
import { formatActionableApiError } from '@/utils/apiError'

// Resolve default audio display name from backend Chinese
const AUDIO_NAME_MAP = {
  '默认': 'boxOther.defaultAudio'
}
const defaultAudioId = '1234567890'
const resolveAudioName = (row) => {
  const name = row.fileName || row.name || ''
  const key = AUDIO_NAME_MAP[name]
  return key ? t(key) : name
}

// 定义组件名称
defineOptions({
  name: 'AudioManagement'
})

const { proxy } = getCurrentInstance()

// Refs
const topBarRef = ref(null)
const multipleTable = ref(null)
const audioRef = ref(null)
const audio = ref(null)
const outputSettings = ref(null)
const outputFileId = ref('')

// Reactive data
const runMode = ref(0) // 0 单机版 1 联网版
const tableData = ref([])
const multipleSelections = ref([])

const topBarData = computed(() => ({
  formList: [
    {
      label: t('boxOther.audioName'),
      model: 'fileName'
    }
  ]
}))

const formData = reactive({
  fileName: ''
})

const pageData = reactive({
  pageSize: 10,
  pageNum: 1,
  total: 0
})

const addDialogVisible = ref(false)
const fileNameString = ref('')
const audioFile = ref(null)
const uploadError = ref('')

// Methods
function formatDate(timestamp) {
  return timestamp ? moment(timestamp).format('YYYY-MM-DD HH:mm:ss') : ''
}

function init() {
  const params = {
    fileName: formData.fileName,
    pageNum: pageData.pageNum,
    pageSize: pageData.pageSize
  }
  proxy.$API.queryAudioFile(params).then((res) => {
    tableData.value = res.resData.audioFileList
    pageData.total = res.resData.totalCount
  })
}

function searchList() {
  pageData.pageNum = 1
  init()
}

function handleSelectionChange(val) {
  multipleSelections.value = val.filter(selectable).map((item) => item.fileId)
}

function handleSizeChange(val) {
  pageData.pageSize = val
  init()
}

function handleCurrentChange(val) {
  pageData.pageNum = val
  init()
}

function selectable(row) {
  return row.fileId !== defaultAudioId && row.fileId !== outputFileId.value
}

function setOutputFile(fileId) {
  outputFileId.value = fileId
  if (!multipleSelections.value.includes(fileId)) return
  multipleSelections.value = multipleSelections.value.filter(id => id !== fileId)
  const row = tableData.value.find(file => file.fileId === fileId)
  if (row) multipleTable.value?.toggleRowSelection(row, false)
}

function handleChange(file, fileList) {
  uploadError.value = ''
  const rawFile = file.raw || file
  const lowerName = (rawFile.name || '').toLowerCase()
  const isMP3orWAV = lowerName.endsWith('.mp3') || lowerName.endsWith('.wav')
  if (!isMP3orWAV) {
    audioFile.value = null
    fileNameString.value = ''
    audioRef.value?.clearFiles?.()
    proxy.$message.error(t('boxOther.audioUploadFormatError'))
    return
  }
  if (!Number.isSafeInteger(rawFile.size) || rawFile.size <= 0) {
    audioFile.value = null
    fileNameString.value = ''
    audioRef.value?.clearFiles?.()
    proxy.$message.error(t('api.error.UpLoadDataEmpty'))
    return
  }

  // el-upload does not expose its internal uploadFiles, so track the selected
  // file ourselves. show-file-list is false, so only the latest pick matters.
  audioFile.value = rawFile
  fileNameString.value = rawFile.name
}

async function saveAudio() {
  uploadError.value = ''
  if (!audioFile.value) {
    return proxy.$message.warning(t('boxOther.selectAudioFile'))
  }

  let stagedUpload
  try {
    stagedUpload = await uploadFileInChunks(audioFile.value, { api: proxy.$API, purpose: UploadPurpose.AUDIO })
    if (!stagedUpload.uploadId) throw new Error(t('validate.missingUploadId'))
    await proxy.$API.boxImportFile({
      importType: 5,
      uploadId: stagedUpload.uploadId
    })
    proxy.$message.success(t('validate.uploadSucceeded'))
    searchList()
    outputSettings.value?.refreshFiles()
    addDialogVisible.value = false
  } catch (error) {
    const apiError = formatActionableApiError(error, translateApiMessage, t)
    uploadError.value = apiError.messageKey === 'api.error.ExistedName'
      ? t('boxOther.audioDuplicateName')
      : apiError.displayMessage || t('api.requestFailed')
    if (stagedUpload?.uploadId) {
      try {
        await proxy.$API.cancelAtomicModelUpload({ uploadId: stagedUpload.uploadId })
      } catch (_) {
        // The staging service also expires abandoned sessions by TTL.
      }
    }
    // Keep the reason visible in the dialog after any transient toast fades.
  }
}

let playbackUrl = ''
async function fetchAudio(item) {
  const response = await fetch('/gtw/cwai/Audio/DownloadAudioFile', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json', token: localStorage.getItem('mtk') || '', mtk: localStorage.getItem('mtk') || '' },
    body: JSON.stringify({ fileId: item.fileId })
  })
  if (!response.ok || (response.headers.get('content-type') || '').includes('application/json')) {
    throw new Error(t('api.fileFetchFailed'))
  }
  const blob = await response.blob()
  const extension = (item.filePath || '').split('.').pop().toLowerCase()
  const type = { ogg: 'audio/ogg', mp3: 'audio/mpeg', wav: 'audio/wav' }[extension] || 'application/octet-stream'
  return new Blob([blob], { type })
}

async function playAudio(item) {
  try {
    const blob = await fetchAudio(item)
    if (playbackUrl) URL.revokeObjectURL(playbackUrl)
    playbackUrl = URL.createObjectURL(blob)
    audio.value.src = playbackUrl
    await audio.value.play()
  } catch (_) {
    proxy.$message.error(t('api.fileFetchFailed'))
  }
}

async function downloadAudio(item) {
  try {
    const url = URL.createObjectURL(await fetchAudio(item))
    const a = document.createElement('a')
    a.href = url
    a.download = item.fileName === '默认' ? 'beep.ogg' : item.fileName
    document.body.appendChild(a)
    a.click()
    document.body.removeChild(a)
    URL.revokeObjectURL(url)
    proxy.$message.success(t('common.operationSucceeded'))
  } catch (_) {
    proxy.$message.error(t('api.fileFetchFailed'))
  }
}

onBeforeUnmount(() => {
  if (playbackUrl) URL.revokeObjectURL(playbackUrl)
})

async function deleteAudio(fileIdList) {
  try {
    await proxy.$confirm(t('boxOther.deleteAudioConfirm'), t('common.notice'), { type: 'warning' })
  } catch {
    return
  }
  if (fileIdList.includes(outputFileId.value)) {
    proxy.$message.error(t('localAudioOut.reasons.localAudioFileInUse'))
    return
  }
  let refreshOutput = false
  try {
    const { resData } = await proxy.$API.deleteAudioFile({ fileIdList })
    const failed = resData?.failedList
    if (!Array.isArray(failed)) {
      proxy.$message.error(t('validate.deleteFailed'))
    } else if (failed.some(item => item.resMsg === 'localAudioFileInUse')) {
      refreshOutput = true
      proxy.$message.error(t('localAudioOut.reasons.localAudioFileInUse'))
    } else if (failed.some(item => item.resMsg === 'File In Using')) {
      proxy.$message.error(t('boxOther.audioLinkedError'))
    } else if (failed.length) {
      proxy.$message.error(t('validate.deleteFailed'))
    } else {
      proxy.$message.success(t('common.operationSucceeded'))
    }
  } catch (error) {
    if (!error?.response && error?.resCode === undefined) proxy.$message.error(t('api.networkError'))
  }
  multipleTable.value?.clearSelection()
  searchList()
  if (refreshOutput) outputSettings.value?.refresh()
  else outputSettings.value?.refreshFiles()
}

function handleAdd() {
  if (pageData.total >= 1000)
    return proxy.$message.error(t('boxOther.audioLimitReached', { n: 1000 }))
  addDialogVisible.value = true
}

function closeAdd() {
  uploadError.value = ''
  audioRef.value?.clearFiles?.()
  audioFile.value = null
  fileNameString.value = ''
}

// Lifecycle
onMounted(() => {
  init()
})
</script>

<style lang="scss" scoped>
.table-container {
  background-color: var(--theme-surface, #fff);
  padding: 0 15px;
  margin-top: 16px;

  .table-header {
    display: flex;
    justify-content: space-between;
    align-items: center;
    padding: 10px 0;
  }
}

:deep(.el-upload--text) {
  display: flex;
  align-items: center;

  .el-input {
    width: 60%;
    margin-right: 10px;
  }

  .preview-btn {
    height: 32px;
  }
}

.warning-icon {
  color: var(--theme-accent, #1890ff);
  margin-right: 5px;
}

.audio-upload-error {
  color: var(--el-color-danger);
  margin-top: 8px;
}

.operation-tools {
  .el-button {
    padding: 0;
    margin-left: 0;
  }
}

.span-right10 {
  cursor: pointer;
  margin-right: 10px;
}

.danger-text {
  color: var(--el-color-danger) !important;
}

.primary-text {
  color: var(--el-color-primary) !important;
}
</style>
