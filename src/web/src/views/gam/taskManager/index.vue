<template>
  <div class="ui-admin-page video-access-page">
    <TopBar ref="topBarRef" @init="init" @search="searchList" @reset="resetList" :active="true" />
    <div class="mv-table-wrap">
      <div class="taskButton">
        <span></span>
        <div v-if="runMode == 0">
          <el-button id="onboarding-add-channel" size="small" type="primary" @click="addChannelClick">{{ t('action.add') }}</el-button>
          <el-button id="gb28181-access" size="small" type="primary" :title="t('gbAccess.title')" @click="gb28181Dialog.open()" class="ui-secondary-button">GB28181</el-button>
          <el-dropdown @command="handleBatchCommand" :disabled="multipleSelection.length == 0">
            <el-button size="small" type="primary" style="margin-left: 8px;" :disabled="multipleSelection.length == 0" class="ui-secondary-button">
              {{ t('action.batchOperation') }}
            </el-button>
            <template #dropdown>
              <el-dropdown-menu>
                <el-dropdown-item command="deleteChannel">{{ t('action.deleteChannel') }}</el-dropdown-item>
                <el-dropdown-item command="startTask">{{ t('action.startService') }}</el-dropdown-item>
                <el-dropdown-item command="stopTask">{{ t('action.stopService') }}</el-dropdown-item>
                <el-dropdown-item command="deleteTask">{{ t('action.deleteService') }}</el-dropdown-item>
              </el-dropdown-menu>
            </template>
          </el-dropdown>
        </div>
      </div>
      <!-- 表格数据 -->
      <el-table ref="tableRef" :data="tableData" tooltip-effect="dark" @selection-change="handleSelectionChange" :row-style="rowClass" stripe class="customer-no-border-table" :max-height="tableMaxHeight" :span-method="spanTaskColumns" :style="{ '--task-runtime-share': taskRuntimeWidth + 'fr' }">
        <el-table-column type="selection" width="40"></el-table-column>
        <el-table-column type="index" :label="t('field.no')" width="48" class-name="channel-index-cell">
          <template #default="scope">
            <span>{{ ((pageData.pageNum - 1) * pageData.pageSize) + scope.$index + 1 }}</span>
          </template>
        </el-table-column>
        <el-table-column :label="t('field.channelInfo')" prop="channelName" min-width="176">
          <template #default="scope">
            <div class="channel-identity">
              <div class="channel-heading">
                <div class="channel-name" :title="scope.row.channelName">{{ scope.row.channelName }}</div>
                <div class="channel-state" :aria-label="t('field.channelStatus')">
                  <template v-if="scope.row.channelStatus == 3">
                    <span v-if="scope.row.channelType !== 3" class="channel-status is-online">{{ t('status.online') }}</span>
                    <span class="channel-status-error">({{ t('status.unsupportedResolution') }})</span>
                  </template>
                  <template v-else-if="scope.row.channelStatus == 2">
                    <span v-if="scope.row.channelType !== 3" class="channel-status is-online">{{ t('status.online') }}</span>
                    <span class="channel-status-error">({{ t('status.validationError') }})</span>
                  </template>
                  <template v-else-if="isOnvifStreamPending(scope.row)">
                    <span class="channel-status is-pending">{{ t('onvif.streamPending') }}</span>
                  </template>
                  <template v-else-if="scope.row.channelStatus == 1">
                    <span class="channel-status is-online">{{ t('status.online') }}</span>
                  </template>
                  <template v-else>
                    <span v-if="scope.row.channelType !== 3" class="channel-status is-offline">{{ t('status.offline') }}</span>
                  </template>
                </div>
              </div>
              <div v-if="cameraStatusReason(scope.row)" class="channel-error">{{ cameraStatusReason(scope.row) }}</div>
              <div class="channel-id" :title="t('field.channelNo') + localeColon + scope.row.videoChannelId">{{ scope.row.videoChannelId }}</div>
            </div>
          </template>
        </el-table-column>
        <el-table-column :label="t('glossary.scenarioTask')" prop="taskList" min-width="164" class-name="channel-tasks-cell">
          <template #default="scope">
            <div class="channel-tasks">
              <div class="channel-task-row" v-for="(item, index) in scope.row.taskList" :key="index">
                <div class="task-identity">
                  <div class="task_text" :title="resolveResourceAlgorithmName(item)">{{ resolveResourceAlgorithmName(item) }}</div>
                  <div class="task-schedule" :title="resolveScheduleName(item.scheduleName)">{{ resolveScheduleName(item.scheduleName) }}</div>
                </div>
                <div id="onboarding-task-switch" class="task-runtime">
                  <el-switch class="task-switch" v-model="item.enableStatus" active-color="var(--theme-success, #216e53)" :active-value="1" :inactive-value="0" :aria-label="resolveResourceAlgorithmName(item) + localeColon + t('field.enabled')" @change="taskEnableChange(item, scope.row.videoChannelId)"></el-switch>
                  <span v-if="item.status == 1" class="task-runtime-state is-running">{{ t('status.running') }}</span>
                  <span v-if="item.status == 0" class="task-runtime-state is-stopped">{{ t('status.stopped') }}</span>
                  <span v-if="item.status == -1" class="task-runtime-state is-paused">{{ t('status.paused') }}</span>
                  <span v-if="item.status == 2" class="task-runtime-state is-abnormal">{{ t('status.abnormal') }}</span>
                </div>
              </div>
              <div v-if="!scope.row.taskList?.length" class="channel-task-row is-empty">
                <span class="task-identity">—</span>
                <span class="task-runtime">—</span>
              </div>
            </div>
          </template>
        </el-table-column>
        <el-table-column :label="t('glossary.runningStatus')" column-key="taskRuntime" :min-width="taskRuntimeWidth" />
        <el-table-column :label="t('glossary.accessType')" prop="channelType" :min-width="currentLocale === 'en-US' ? 98 : 96" show-overflow-tooltip>
          <template #default="scope">
            <span>{{ channelTypeLabel(scope.row.channelType) }}</span>
          </template>
        </el-table-column>
        <el-table-column :label="t('field.videoParameters')" min-width="144">
          <template #default="scope">
            <div class="video-parameters">
              <span class="video-resolution">{{ scope.row.width ? scope.row.width + ' × ' + scope.row.height : '—' }}</span>
              <div v-if="!isOnvifStreamPending(scope.row)" class="video-parameters-meta">
                <span v-if="scope.row.codec" :title="t('field.videoCodec')">{{ scope.row.codec }}</span>
                <span v-if="scope.row.fps" :title="t('glossary.frameRate')">{{ Math.ceil(scope.row.fps) }} fps</span>
              </div>
            </div>
          </template>
        </el-table-column>
        <el-table-column prop="handle" :label="t('field.actions')" width="164" fixed="right" class-name="ops-wrap-cell">
          <template #default="scope">
            <div class="operation-tools">
              <div class="operation-line">
                <el-button link class="primary-text ui-action ui-action-view" @click="handleDetailChannel(scope.row)">{{ t('action.details') }}</el-button>
                <el-button v-if="runMode != 1" link class="primary-text ui-action ui-action-edit" @click="handleEditChannel(scope.row)">{{ t('action.edit') }}</el-button>
                <el-dropdown trigger="click" placement="bottom-end">
                  <el-button link class="channel-more-actions" :title="t('field.actions')" :aria-label="t('field.actions') + localeColon + scope.row.channelName">•••</el-button>
                  <template #dropdown>
                    <el-dropdown-menu>
                      <el-dropdown-item :disabled="scope.row.channelStatus == 3 || (scope.row.channelStatus == 0 && ![2, 3].includes(scope.row.channelType))" @click="handleChannelPic(scope.row)">{{ t('action.snapshot') }}</el-dropdown-item>
                      <el-dropdown-item v-if="scope.row.channelType == 3 && runMode != 1" @click="handleVideoDownload(scope.row)">{{ t('action.videoDownload') }}</el-dropdown-item>
                      <el-dropdown-item v-if="runMode != 1" divided class="channel-delete-action" @click="handleDeleteChannel(scope.row)">{{ t('action.delete') }}</el-dropdown-item>
                    </el-dropdown-menu>
                  </template>
                </el-dropdown>
              </div>
              <div class="operation-line" v-if="runMode != 1">
                <el-button id="onboarding-allocate-btn" :disabled="scope.row.channelStatus == 3 || (scope.row.channelStatus == 0 && ![2, 3].includes(scope.row.channelType))" link class="primary-text ui-action ui-action-settings" @click="handleAllocateClick(scope.row)">{{ t('action.allocateTask') }}</el-button>
              </div>
            </div>
          </template>
        </el-table-column>
      </el-table>

      <!-- 分页组件 -->
      <div class="pagination-container">
        <el-pagination ref="paginationRef" v-model:current-page="pageData.pageNum" v-model:page-size="pageData.pageSize" :page-sizes="[10, 20, 50, 100]" :total="pageData.total" layout="total, sizes, prev, pager, next, jumper" @size-change="handleSizeChange" @current-change="handleCurrentChange" />
      </div>
    </div>

    <el-dialog :title="channelDialogTitle" v-model="channelDialogVisible" :width="channelForm.channelType === 7 ? 'min(720px, calc(100vw - 48px))' : '550px'" @close="resetchannelForm" class="ui-admin-dialog ui-scroll-dialog">
      <el-form v-if="channelDialogVisible" :model="channelForm" :rules="channelFormRules" ref="channelFormRef" :class="{ 'gb-channel-edit-form': channelForm.channelType === 7 }" :label-position="channelForm.channelType === 7 ? 'top' : 'right'" :label-width="channelForm.channelType === 7 ? 'auto' : currentLocale === 'en-US' ? '190px' : '140px'">
        <el-form-item :label="t('field.channelNo') + localeColon" prop="videoChannelId" required v-if="channelDialogMode === 'edit'">
          <el-input class="form-item-content" v-model="channelForm.videoChannelId" autocomplete="off" size="small" disabled />
        </el-form-item>
        <el-form-item :label="t('glossary.accessType') + localeColon" prop="channelType">
          <el-select id="onboarding-channel-type" popper-class="onboarding-type-popper" class="form-item-content" v-model="channelForm.channelType" :disabled="channelDialogMode === 'edit'" :placeholder="t('placeholder.select', { field: t('glossary.accessType') })" size="small" @change="channelTypeChange">
            <el-option label="RTSP" :value="0"></el-option>
            <el-option label="ONVIF" :value="2"></el-option>
            <el-option label="HLS" :value="1"></el-option>
            <el-option label="GB28181" :value="7"></el-option>
            <el-option :label="t('glossary.usbCamera')" :value="6"></el-option>
            <el-option :label="t('glossary.offlineVideo')" :value="3"></el-option>
          </el-select>
        </el-form-item>
        <el-form-item :label="t('field.channelName') + localeColon" prop="channelName">
          <el-input id="onboarding-channel-name" class="form-item-content" v-model="channelForm.channelName" autocomplete="off" size="small" />
        </el-form-item>
        <!-- USB摄像头接入类型 -->
        <template v-if="channelForm.channelType === 6">
          <el-form-item :label="t('field.usbDeviceIndex') + localeColon" prop="usbDeviceIndex">
            <el-select class="form-item-content" v-model="channelForm.usbDeviceIndex" :placeholder="t('placeholder.select', { field: t('field.usbDeviceIndex') })" size="small">
              <el-option v-for="item in usbCameraList" :key="item.value" :label="item.label" :value="item.value"></el-option>
            </el-select>
            <div class="form-item-tip">{{ t('validate.usbDeviceTip') }}</div>
          </el-form-item>
          <el-form-item :label="t('field.usbResolution') + localeColon" prop="usbResolutionTier">
            <el-select class="form-item-content" v-model="channelForm.usbResolutionTier" :placeholder="t('placeholder.select', { field: t('field.usbResolution') })" size="small">
              <el-option label="1080P" :value="0"></el-option>
              <el-option label="720P" :value="1"></el-option>
              <el-option label="640P" :value="2"></el-option>
            </el-select>
          </el-form-item>
        </template>
        <el-form-item :label="t('gbAccess.channelId') + localeColon" prop="gbDeviceId" v-if="channelForm.channelType === 7">
          <el-input class="form-item-content" v-model.trim="channelForm.gbDeviceId" autocomplete="off" size="small" />
        </el-form-item>
        <el-form-item :label="t('field.address') + localeColon" prop="url" v-if="channelForm.channelType !== 3 && channelForm.channelType !== 6 && channelForm.channelType !== 7">
          <el-input class="form-item-content" v-model="channelForm.url" autocomplete="off" size="small" />
        </el-form-item>
        <!-- 离线视频类型 -->
        <el-form-item :label="t('glossary.uploadVideo') + localeColon" prop="videoFileList" v-if="channelForm.channelType === 3 && channelDialogMode !== 'edit'">
          <el-upload id="onboarding-upload-video" class="form-item-content" drag action="" :http-request="handleVideoUpload" :file-list="channelForm.videoFileList" :limit="1" :on-remove="handleRemove" :before-upload="beforeVideoUpload" accept=".avi,.mp4,.mkv,.dav">
            <i class="el-icon-upload"></i>
            <div class="el-upload__text">{{ t('validate.dragUploadHint', { clickUpload: t('action.clickUpload') }) }}</div>
          </el-upload>
        </el-form-item>
        <el-form-item v-if="false" :label="t('field.externalChannelNo') + localeColon" prop="externalChannelNo">
          <el-input class="form-item-content" v-model="channelForm.externalChannelNo" autocomplete="off" size="small" />
        </el-form-item>
        <!-- 离线视频说明 -->
        <el-form-item v-if="channelForm.channelType === 3 && channelDialogMode !== 'edit'">
          <div class="form-item-content tip-content">
            <i class="el-icon-info"></i>
            {{ t('validate.videoUploadTip', { types: 'AVI、MP4、MKV、DAV' }) }}
          </div>
        </el-form-item>
      </el-form>
      <template #footer>
        <div class="dialog-footer channel-dialog-footer">
          <el-button size="small" @click="channelDialogVisible = false">{{ t('action.cancel') }}</el-button>
          <el-button id="onboarding-save-channel" size="small" type="primary" @click="submitAddChannel">{{ t('action.save') }}</el-button>
        </div>
      </template>
    </el-dialog>

    <el-dialog :title="t('glossary.channelPhoto')" v-model="channelPicDialogVisible" center width="740px" class="ui-admin-dialog">
      <div>
        <img ref="image" class="channel-img" :src="channelImgSrc" @error="setDefaultImage">
      </div>
    </el-dialog>

    <chanel-detail-dialog v-model:visible="channelDetailVisible" :detailChannel="channelDetailObj"></chanel-detail-dialog>
    <OnvifDialog ref="onvifDialog" @saved="init" />
    <Gb28181Dialog ref="gb28181Dialog" @saved="init" />
  </div>
</template>
<script setup>
import {
  ref,
  reactive,
  computed,
  getCurrentInstance,
  nextTick,
  onMounted,
  onUnmounted
} from 'vue'
import { t, localeColon, currentLocale } from '@/i18n'
import { cameraStatusReason, isOnvifStreamPending } from '@/utils/cameraStatus'
import {
  uploadFileInChunks,
  UploadPurpose
} from '@/utils/chunkUpload'
import { resolveResourceAlgorithmName } from '@/utils/i18nResource'
import TopBar from './components/algorithmTopBar.vue'
import chanelDetailDialog from './components/chanelDetailDialog.vue'
import defaultImage from '@/assets/CatchPhoto.png'
import OnvifDialog from './components/OnvifDialog.vue'
import Gb28181Dialog from './components/Gb28181Dialog.vue'
const gb28181Dialog = ref()
const onvifDialog = ref()

// Map backend default schedule names → i18n keys
const SCHEDULE_NAME_MAP = {
  '全天候': 'boxOther.scheduleNameAllDay',
  '工作日': 'boxOther.scheduleNameWeekday',
  '周末工作': 'boxOther.scheduleNameWeekend'
}
const resolveScheduleName = (name) => {
  if (!name) return ''
  const key = SCHEDULE_NAME_MAP[name]
  return key ? t(key) : name
}

const { proxy } = getCurrentInstance()

const runMode = ref(0) // 0 standalone 1 connected
const channelDialogVisible = ref(false)
const channelDialogMode = ref('add') // 'add' | 'edit'
const channelDialogTitle = computed(() =>
  channelDialogMode.value === 'edit' ? t('action.editChannel') : t('action.addChannel')
)
const channelDetailVisible = ref(false)
const channelPicDialogVisible = ref(false)
const channelDetailObj = ref({})
const channelForm = reactive({
  videoChannelId: '',
  channelType: 0,
  channelName: '',
  url: '',
  gbDeviceId: '',
  externalChannelNo: '',
  videoFileList: [],
  tempVideoPath: '',
  usbDeviceIndex: '',
  usbResolutionTier: ''
})
const channelFormRules = {
  channelType: [
    { required: true, message: () => t('validate.selectAccessType'), trigger: 'change' }
  ],
  channelName: [
    { required: true, message: () => t('validate.enterChannelName'), trigger: 'blur' },
    { max: 32, message: () => t('validate.channelNameMax', { n: 32 }), trigger: 'blur' }
  ],
  url: [
    {
      validator: (rule, value, callback) => validateURL(rule, value, callback),
      trigger: 'blur'
    }
  ],
  videoFileList: [
    { required: true, message: () => t('validate.uploadVideoFile'), trigger: 'change' }
  ],
  usbDeviceIndex: [
    { required: true, message: () => t('validate.selectUsbDevice'), trigger: 'change' }
  ],
  usbResolutionTier: [
    { required: true, message: () => t('validate.selectResolution'), trigger: 'change' }
  ],
  gbDeviceId: [
    { required: true, message: () => t('validate.enterGbDeviceId'), trigger: 'blur' },
    { pattern: /^\d{20}$/, message: () => t('validate.gbDeviceIdFormat'), trigger: 'blur' }
  ],
  externalChannelNo: [
    { max: 128, message: () => t('validate.externalChannelNoMax', { n: 128 }), trigger: 'blur' }
  ]
}
const tableData = ref([])
const pageData = reactive({ pageNum: 1, pageSize: 10, total: 0 })
const formData = reactive({})
const multipleSelection = ref([])
const algorithms = ref(JSON.parse(localStorage.getItem('algorithms')))
const channelImgSrc = ref('')
const usbCameraList = ref([])

const channelFormRef = ref(null)
const tableRef = ref(null)
const paginationRef = ref(null)
const tableMaxHeight = ref(600)
const taskRuntimeWidth = computed(() => currentLocale.value === 'en-US' ? 148 : 144)

// Keep real task/status headers while sharing each task's row height in the body.
const spanTaskColumns = ({ column }) => {
  if (column.property === 'taskList') return [1, 2]
  if (column.columnKey === 'taskRuntime') return [0, 0]
  return [1, 1]
}

const calculateTableHeight = () => {
  nextTick(() => {
    const tableEl = tableRef.value ? tableRef.value.$el || tableRef.value : null
    const paginationEl = paginationRef.value
      ? paginationRef.value.$el || paginationRef.value
      : null
    const top = tableEl ? tableEl.getBoundingClientRect().top : 0
    const paginationHeight = paginationEl
      ? paginationEl.getBoundingClientRect().height
      : 72
    const bottomPadding = 24
    const viewportH = window.innerHeight
    tableMaxHeight.value = Math.max(
      200,
      viewportH - top - paginationHeight - bottomPadding - 30
    )
  })
}

const handleResize = () => {
  calculateTableHeight()
}

onMounted(() => {
  init()
  window.addEventListener('resize', handleResize)
})

onUnmounted(() => {
  window.removeEventListener('resize', handleResize)
})

const channelTypeLabel = (value) => {
  switch (value) {
    case 0:
      return 'RTSP'
    case 1:
      return 'HLS'
    case 2:
      return 'ONVIF'
    case 6:
      return t('glossary.usbCamera')
    case 7:
      return 'GB28181'
    case 3:
      return t('glossary.offlineVideo')
    default:
      return ''
  }
}

function validateURL(rule, value, callback) {
  if (!value) {
    channelForm.channelType == 0
      ? callback(new Error(t('validate.enterStreamUrl', { protocol: 'RTSP' })))
      : callback(new Error(t('validate.enterStreamUrl', { protocol: 'HLS' })))
  } else {
    if (value.length > 2048) {
      channelForm.channelType == 0
        ? callback(new Error(t('validate.streamUrlMax', { protocol: 'RTSP', n: 2048 })))
        : callback(new Error(t('validate.streamUrlMax', { protocol: 'HLS', n: 2048 })))
    } else if (
      channelForm.channelType == 0 &&
      !value.toLowerCase().startsWith('rtsp')
    ) {
      callback(new Error(t('validate.rtspPrefix')))
    } else if (
      channelForm.channelType == 1 &&
      !value.toLowerCase().startsWith('hls') &&
      !value.toLowerCase().startsWith('http')
    ) {
      callback(new Error(t('validate.hlsPrefix')))
    }
  }
  callback()
}

const handleVideoUpload = (param) => {
  const file = param.file
  channelForm.videoFileList = [file]
  nextTick(() => {
    channelFormRef.value?.clearValidate('videoFileList')
  })
}

const handleRemove = () => {
  channelForm.videoFileList = []
  channelForm.tempVideoPath = ''
}

const beforeVideoUpload = (file) => {
  const hasContent = Number.isSafeInteger(file.size) && file.size > 0
  // Validate by extension, not MIME: browsers report inconsistent/empty MIME
  // for .avi and .dav, and the backend gates on extension anyway.
  const lowerName = (file.name || '').toLowerCase()
  const dotIdx = lowerName.lastIndexOf('.')
  const ext = dotIdx >= 0 ? lowerName.slice(dotIdx) : ''
  const isType = ['.mp4', '.mkv', '.avi', '.dav'].includes(ext)
  if (!isType) {
    proxy.$message.error(t('validate.videoFormatSupported', { types: 'AVI, MP4, MKV, DAV' }))
    return false
  }
  if (!hasContent) {
    proxy.$message.error(t('api.error.UpLoadDataEmpty'))
    return false
  }
  return true
}

const composeUsbUrl = (deviceIndex, tier) => {
  const index = deviceIndex !== undefined ? deviceIndex : 0
  const resolutionTier = tier !== undefined ? tier : 0
  return 'usb://' + index + '?tier=' + resolutionTier
}

const uploadVideoByChunk = async (file) => {
  const result = await uploadFileInChunks(file, { api: proxy.$API, purpose: UploadPurpose.VIDEO })
  if (!result.uploadId) {
    throw new Error(t('validate.tempVideoPathMissing'))
  }
  return {
    uploadId: result.uploadId
  }
}

const submitAddChannel = () => {
  channelFormRef.value?.validate(async (valid) => {
    if (valid) {
      const loading = proxy.$loading({
        lock: true,
        background: 'rgba(0, 0, 0, 0.7)'
      })
      try {
        if (channelForm.channelType === 7) {
          channelForm.url = 'gb28181://' + channelForm.gbDeviceId
        }
        if (channelForm.channelType === 6) {
          channelForm.url = composeUsbUrl(
            channelForm.usbDeviceIndex,
            channelForm.usbResolutionTier
          )
        }
        if (
          channelForm.channelType === 3 &&
          channelDialogMode.value !== 'edit'
        ) {
          if (!channelForm.videoFileList.length) {
            proxy.$message.error(t('validate.uploadVideoFile'))
            loading.close()
            return
          }
          const rawFile = channelForm.videoFileList[0]
          const file = rawFile.raw || rawFile
          const stagedVideo = await uploadVideoByChunk(file)
          const payload = {
            channelName: channelForm.channelName,
            channelCode: channelForm.externalChannelNo,
            uploadId: stagedVideo.uploadId
          }
          try {
            await proxy.$API.boxAddVideoChannel(payload)
          } catch (error) {
            try {
              await proxy.$API.cancelAtomicModelUpload({ uploadId: stagedVideo.uploadId })
            } catch (_) {
              // Preserve the consumer failure; server-side cleanup is idempotent/TTL-backed.
            }
            throw error
          }
        } else if (channelDialogMode.value === 'edit') {
          await proxy.$API.boxUpdateCamera(channelForm)
        } else {
          delete channelForm.videoFileList
          await proxy.$API.boxAddCamera(channelForm)
        }
        delayInit(loading)
      } catch (error) {
        loading.close()
      }
    }
  })
}

const delayInit = (loading) => {
  setTimeout(() => {
    proxy.$message.success(t('common.operationSucceeded'))
    channelDialogVisible.value = false
    loading.close()
    init()
  }, 3000)
}

const queryUsbCameraList = () => {
  proxy.$API.queryUsbCameraList({}).then((res) => {
    const { resData } = res
    usbCameraList.value = (resData?.rows || []).map((item) => ({
      label: `${item.devicePath}（usb://${item.usbDeviceIndex}）`,
      value: item.usbDeviceIndex
    }))
  })
}

const channelTypeChange = (val) => {
  if (val === 7) {
    channelDialogVisible.value = false
    nextTick(() => gb28181Dialog.value.open())
    return
  }
  if (val === 2) {
    channelDialogVisible.value = false
    nextTick(() => onvifDialog.value.open())
    return
  }
  if (val === 6) {
    queryUsbCameraList()
  }
  if (val !== 7) {
    channelForm.gbDeviceId = ''
  }
  channelFormRef.value && channelFormRef.value.clearValidate()
}

const resetchannelForm = () => {
  if (!channelForm.videoFileList) {
    channelForm.videoFileList = []
  }
}

const handleDetailChannel = (row) => {
  channelDetailVisible.value = true
  channelDetailObj.value = {
    videoChannelId: row.videoChannelId,
    channelType: row.channelType,
    width: row.width,
    height: row.height,
    resolution: row.width && row.height ? `${row.width} × ${row.height}` : '',
    channelTypeLabel: channelTypeLabel(row.channelType),
    channelName: row.channelName,
    usbDeviceIndex: row.usbDeviceIndex || '',
    usbResolutionTier: row.usbResolutionTier || '',
    codec: isOnvifStreamPending(row) ? '' : row.codec || '',
    fps: isOnvifStreamPending(row) ? '' : row.fps || '',
    url: row.url || '',
    externalChannelNo: row.externalChannelNo || '',
    algorithms: (row.taskList || []).map((item) => ({
      name: item.algorithmName,
      algorithmCode: item.algorithmCode,
      algorithmId: item.algorithmId,
      status: item.status,
      statusText:
        item.status === 1
          ? t('status.running')
          : item.status === 0
          ? t('status.stopped')
          : item.status === -1
          ? t('status.paused')
          : t('status.abnormal'),
      workday: resolveScheduleName(item.scheduleName)
    })),
    channelStatus: row.channelStatus,
    statusReason: row.statusReason
  }
}

const handleEditChannel = (row) => {
  if (row.channelType === 2) {
    onvifDialog.value.open(row)
    return
  }
  channelDialogVisible.value = true
  channelFormRef.value && channelFormRef.value.resetFields?.()
  channelDialogMode.value = 'edit'
  let usbDeviceIndex = row.usbDeviceIndex || ''
  let usbResolutionTier = row.usbResolutionTier || ''
  let gbDeviceId = ''
  if (row.channelType === 6 && row.url) {
    const urlMatch = row.url.match(/usb:\/\/(\d+)\?tier=(\d+)/)
    if (urlMatch) {
      usbDeviceIndex = Number(urlMatch[1])
      usbResolutionTier = Number(urlMatch[2])
    }
  }
  if (row.channelType === 7 && row.url) {
    const urlMatch = row.url.match(/^gb28181:\/\/(\d{20})$/)
    if (urlMatch) {
      gbDeviceId = urlMatch[1]
    }
  }
  Object.assign(channelForm, {
    videoChannelId: row.videoChannelId,
    channelType: row.channelType,
    channelName: row.channelName,
    url: row.url,
    gbDeviceId,
    externalChannelNo: row.externalChannelNo,
    videoFileList: [],
    usbDeviceIndex,
    usbResolutionTier
  })
  if (row.channelType === 6) {
    queryUsbCameraList()
  }
}

const handleChannelPic = (row) => {
  channelPicDialogVisible.value = true
  proxy.$API
    .boxRecaptureImage({ videoChannelId: row.videoChannelId })
    .then((res) => {
      const { resData } = res
      channelImgSrc.value = resData.url
    })
}

const handleVideoDownload = async (row) => {
  const fileName = row.videoChannelId ? row.videoChannelId + '.mp4' : 'download.mp4'
  const response = await fetch(row.url)
  if (!response.ok) return proxy.$message.error(t('api.fileFetchFailed'))
  const blob = await response.blob()
  const url = window.URL.createObjectURL(blob)
  const link = document.createElement('a')
  link.style.display = 'none'
  link.href = url
  link.download = fileName
  document.body.appendChild(link)
  link.click()
  document.body.removeChild(link)
  window.URL.revokeObjectURL(url)
}

const handleAllocateClick = (row) => {
  proxy.$router.push({
    path: '/gam/taskManager/realEditingTask',
    query: {
      resetUrl: proxy.$route.path,
      channelId: row.videoChannelId,
      channelName: row.channelName,
      joinType: ([0, 2, 6, 7].includes(row.channelType)) ? 0 : -1
    }
  })
}

const handleCurrentChange = (page) => {
  pageData.pageNum = page
  init()
}

const handleSizeChange = (pageSize) => {
  pageData.pageSize = pageSize
  init()
}

const searchList = (data) => {
  Object.assign(formData, data)
  pageData.pageNum = 1
  init(true)
}

const resetList = (data, type) => {
  Object.assign(formData, data)
  formData.channelType = type
  formData.category = ''
  pageData.pageNum = 1
  init()
}

const init = () => {
  multipleSelection.value = []
  const params = {
    channelName: formData.channelName,
    channelStatus: formData.channelStatus,
    pageNum: pageData.pageNum,
    pageSize: pageData.pageSize
  }
  proxy.$API.getChannelList(params).then((res) => {
    if (!res) return
    const { resData } = res
    tableData.value = resData.rows
    pageData.total = resData.total
    calculateTableHeight()
  })
}

const handleBatchCommand = (command) => {
  switch (command) {
    case 'deleteChannel': {
      const deleteChannels = multipleSelection.value.map(
        (item) => item.videoChannelId
      )
      const params = { videoChannelIds: deleteChannels }
      proxy
        .$confirm(t('validate.deleteConfirm'), t('common.notice'), {
          confirmButtonText: t('action.delete'),
          cancelButtonText: t('action.cancel'),
          type: 'warning'
        })
        .then(() => proxy.$API.boxBatchDeleteCamera(params))
        .then(() => {
          proxy.$message.success(t('common.operationSucceeded'))
          init()
        })
      break
    }
    case 'deleteTask': {
      const deleteTasks = []
      multipleSelection.value.forEach((item) => {
        item.taskList.forEach((task) => {
          deleteTasks.push({
            channelId: item.videoChannelId,
            algorithmId: task.algorithmId
          })
        })
      })
      if (deleteTasks.length === 0)
        return proxy.$message.warning(t('common.noService'))
      const params = { tasks: deleteTasks }
      proxy
        .$confirm(t('validate.deleteConfirm'), t('common.notice'), {
          confirmButtonText: t('action.delete'),
          cancelButtonText: t('action.cancel'),
          type: 'warning'
        })
        .then(() => proxy.$API.boxBatchdeleteTask(params))
        .then(() => {
          proxy.$message.success(t('common.operationSucceeded'))
          init()
        })
      break
    }
    case 'startTask': {
      const startTasks = []
      multipleSelection.value.forEach((item) => {
        item.taskList.forEach((task) => {
          startTasks.push({
            channelId: item.videoChannelId,
            algorithmId: task.algorithmId,
            switch: 1
          })
        })
      })
      if (startTasks.length === 0) return proxy.$message.warning(t('common.noService'))
      const params = { tasks: startTasks }
      proxy.$API.boxBatchSwitchTask(params).then(() => {
        proxy.$message.success(t('common.operationSucceeded'))
        init()
      })
      break
    }
    case 'stopTask': {
      const stopTasks = []
      multipleSelection.value.forEach((item) => {
        item.taskList.forEach((task) => {
          stopTasks.push({
            channelId: item.videoChannelId,
            algorithmId: task.algorithmId,
            switch: 0
          })
        })
      })
      if (stopTasks.length === 0) return proxy.$message.warning(t('common.noService'))
      const params = { tasks: stopTasks }
      proxy.$API.boxBatchSwitchTask(params).then(() => {
        proxy.$message.success(t('common.operationSucceeded'))
        init()
      })
      break
    }
  }
}

const addChannelClick = () => {
  channelDialogMode.value = 'add'
  Object.assign(channelForm, {
    videoChannelId: '',
    channelType: 0,
    channelName: '',
    url: '',
    gbDeviceId: '',
    externalChannelNo: '',
    videoFileList: [],
    usbDeviceIndex: '',
    usbResolutionTier: ''
  })
  channelDialogVisible.value = true
  channelFormRef.value && channelFormRef.value.resetFields?.()
}

const handleSelectionChange = (data) => {
  multipleSelection.value = data
}

const selectRow = ref([])

const rowClass = ({ rowIndex }) => {
  if (selectRow.value.includes(rowIndex)) {
    return { 'background-color': 'var(--theme-accent-soft, rgba(185, 221, 249, 0.75))' }
  }
}

const handleDeleteChannel = (row) => {
  proxy
    .$confirm(t('validate.deleteConfirm'), t('common.notice'), {
      confirmButtonText: t('action.delete'),
      cancelButtonText: t('action.cancel'),
      type: 'warning'
    })
    .then(() => {
      const params = { videoChannelIds: [row.videoChannelId] }
      return proxy.$API.boxBatchDeleteCamera(params)
    })
    .then(() => {
      proxy.$message.success(t('common.operationSucceeded'))
      init()
    })
}

const taskEnableChange = (item, channelId) => {
  const params = {
    tasks: [
      {
        channelId: channelId,
        algorithmId: item.algorithmId,
        switch: item.enableStatus
      }
    ]
  }
  proxy.$API.boxBatchSwitchTask(params).then(() => {
    proxy.$message.success(t('common.operationSucceeded'))
    init()
  })
}

const setDefaultImage = (e) => {
  e.target.src = defaultImage
}
</script>

<style scoped lang="scss">
.video-access-page {
  display: flex;
  flex-direction: column;
  gap: 12px;
}

.video-access-page > .mv-table-wrap {
  margin: 0;
  padding: 14px;
  border-radius: 6px;
  box-shadow: none;
}

.video-access-page :deep(.topBar-wrap) {
  margin: 0 !important;
}

.video-access-page :deep(.el-table__body td.el-table__cell) {
  padding-top: 8px;
  padding-bottom: 8px;
}

.video-access-page :deep(.el-table__header th.el-table__cell) {
  padding-top: 9px;
  padding-bottom: 9px;
}

.video-access-page :deep(.el-table .channel-index-cell .cell) {
  padding-inline: 8px;
  white-space: nowrap;
}

.channel-error {
  color: var(--el-color-danger);
  font-size: 12px;
  line-height: 1.5;
  overflow-wrap: anywhere;
}
.taskButton {
  display: flex;
  justify-content: space-between;
  align-items: center;
  margin: 0;
  padding: 0 0 12px;

  :deep(.el-button.is-disabled) {
    background-color: var(--theme-surface-soft, #eef1f5) !important;
    border-color: var(--border-color) !important;
    color: var(--text-secondary) !important;
    cursor: not-allowed;
    opacity: 1;
  }
}

.video-access-page :deep(.el-table .cell) {
  padding-inline: 12px;
  word-break: normal;
}

.video-access-page :deep(td.channel-tasks-cell > .cell) {
  padding-inline: 0;
}

.channel-task-row {
  display: grid;
  grid-template-columns: minmax(0, 164fr) minmax(0, var(--task-runtime-share));
  align-items: center;
  min-height: 48px;
  padding: 4px 0;
  box-sizing: border-box;

  + .channel-task-row {
    border-top: 1px solid var(--border-light);
  }

  &.is-empty { color: var(--text-secondary); }
}

.task-identity,
.task-runtime {
  min-width: 0;
  padding-inline: 12px;
}

.task-identity {
  display: flex;
  flex-direction: column;
  gap: 2px;
}

.task-runtime {
  display: flex;
  align-items: center;
  gap: 8px;
}

.task-runtime-state {
  display: inline-flex;
  align-items: center;
  gap: 6px;
  min-width: 0;
  line-height: 20px;
  color: var(--text-secondary);

  &::before {
    content: '';
    width: 6px;
    height: 6px;
    flex: none;
    border-radius: 50%;
    background: currentColor;
  }

  &.is-running { color: var(--success-color); }
  &.is-paused,
  &.is-abnormal { color: var(--warning-color); }
}

.task-schedule {
  color: var(--text-secondary);
  font-size: 12px;
  line-height: 18px;
  overflow-wrap: anywhere;
}

.channel-identity,
.video-parameters {
  display: flex;
  flex-direction: column;
  gap: 3px;
  min-width: 0;
}

.channel-identity { min-height: 48px; justify-content: center; }

.channel-heading {
  display: flex;
  flex-wrap: wrap;
  align-items: baseline;
  gap: 2px 10px;
  min-width: 0;
}

.channel-name {
  min-width: 0;
  color: var(--text-primary);
  font-weight: 500;
  overflow-wrap: anywhere;
}

.channel-id,
.video-parameters-meta {
  color: var(--text-secondary);
  font-size: 12px;
  font-weight: 400;
  line-height: 18px;
  overflow-wrap: anywhere;
}

.channel-state,
.video-parameters-meta {
  display: flex;
  flex-wrap: wrap;
  gap: 2px 8px;
}

.channel-state { font-size: 12px; line-height: 18px; }
.channel-status-error { color: var(--danger-color); overflow-wrap: anywhere; }
.video-resolution { white-space: nowrap; font-variant-numeric: tabular-nums; }
.video-parameters-meta > span + span::before { content: '·'; margin-right: 8px; }

.channel-status {
  display: inline-flex;
  align-items: center;
  gap: 6px;

  &::before {
    content: '';
    width: 6px;
    height: 6px;
    flex: none;
    border-radius: 50%;
    background: currentColor;
  }

  &.is-online { color: var(--success-color); }
  &.is-pending { color: var(--text-secondary); }
  &.is-offline { color: var(--text-secondary); }
}

.mv-table-wrap .stop-button {
  background: var(--theme-success, #34b7b2);
  border-color: var(--theme-success, #34b7b2);
}

.mv-table-wrap .delet-button {
  background: var(--theme-danger, #ef5858);
  border-color: var(--theme-danger, #ef5858);
}

.mv-table-wrap {
  background: var(--theme-surface, white);
  border-radius: 8px;
}

/*表格全选框去除空框*/
.el-table :deep(.DisabledSelection) .cell .el-checkbox__inner {
  display: none;
  position: relative;
}

/*表格全选框改为：选择*/
.el-table :deep(.DisabledSelection) .cell:before {
  position: absolute;
  left: 18px;
}

/*更改多选表头*/
.el-table :deep(.DisabledSelection) .cell .el-checkbox__inner {
  display: none;
  position: relative;
}

.el-table :deep(.DisabledSelection) .cell:before {
  position: absolute;
  left: 16px;
}

.remind-border {
  overflow: auto;
  height: 300px;
  font-family: PingFangSC-Regular;
}

.remind-border-list {
  padding: 10px 20px;
  display: flex;
  justify-content: space-between;
}

.warning-outline {
  display: inline-block;
  width: 20px;
  height: 20px;
  vertical-align: middle;
  // background: url(../../../../assets/diagnose_warning.png) no-repeat center;
  background-size: 100% 100%;
  margin-right: 10px;
  color: var(--theme-danger, red);
  font-size: 16px;
  cursor: pointer;
}

.explain {
  display: flex;
  margin: 12px 12px 0px 12px;
  padding: 12px;
  background-color: var(--theme-surface, #fff);
}

/*算法授权不足*/
.deficiency {
  padding: 10px 20px;
  display: flex;
  justify-content: space-between;
}

.task-node {
  width: 100px;
  white-space: nowrap;
  text-overflow: ellipsis;
  overflow: hidden;
}

.task_text {
  color: var(--text-primary);
  font-weight: 500;
  line-height: 1.45;
  overflow-wrap: anywhere;
}

.video-access-page .operation-tools {
  display: flex;
  flex-direction: column;
  align-items: flex-start;
  gap: 2px;
}

.operation-line {
  display: flex;
  align-items: center;
  gap: 2px 6px;

  &:empty { display: none; }
}

.operation-line > .el-button {
  margin-left: 0;
  padding: 0;
}

.channel-more-actions {
  min-width: 24px;
  min-height: 26px;
  padding: 0 2px;
  color: var(--text-secondary);
  letter-spacing: 1px;
}

.channel-more-actions:focus-visible { outline: 2px solid var(--primary-color); outline-offset: 2px; }
.channel-delete-action { color: var(--danger-color); }

.el-table :deep(.ops-wrap-cell .cell) {
  white-space: normal !important;
  padding-left: 8px;
  padding-right: 8px;
}

.task-switch {
  flex: none;
  margin: 0;
  --el-switch-height: 18px;
  --el-switch-button-size: 14px;
  --el-switch-width: 40px;
}

.runBtn {
  padding: 3px;
}

.runDialog :deep(.el-dialog__body) {
  max-height: 100vh;
}

.el-table :deep(.el-table__fixed-right) {
  height: calc(100% - 6px) !important;
}

.primary-text {
  color: var(--el-color-primary) !important;
}

.danger-text {
  color: var(--el-color-danger) !important;
}

.categroy-type {
  width: 80px;
  overflow: hidden;
  white-space: nowrap;
  text-overflow: ellipsis;
}

.form-item-content {
  width: calc(100% - 80px);
}

.gb-channel-edit-form {
  display: grid;
  grid-template-columns: repeat(2, minmax(0, 1fr));
  gap: 0 20px;

  :deep(.el-form-item) { min-width: 0; margin-bottom: 16px; }
  :deep(.el-form-item__label) { margin-bottom: 6px; padding: 0; line-height: 20px; height: auto; color: var(--text-secondary); font-size: 13px; }
  .form-item-content { width: 100%; }
}

.channel-dialog-footer { display: flex; justify-content: flex-end; gap: 8px; }
.channel-dialog-footer :deep(.el-button + .el-button) { margin-left: 0; }

@media (max-width: 600px) {
  .gb-channel-edit-form { grid-template-columns: minmax(0, 1fr); }
}

.form-item-tip {
  margin-top: 4px;
  font-size: 12px;
  line-height: 18px;
  color: var(--text-secondary);
}

.el-upload__tip {
  line-height: 18px;
  margin-top: 0;
}

.channel-img {
  width: 700px;
  object-fit: 'fill';
  user-select: 'none';
}

.tip-content {
  color: var(--primary-color);
  font-size: 13px;
  line-height: 18px;
}
</style>
