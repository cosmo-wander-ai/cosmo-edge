<template>
  <div ref="contentBox" class="main-body" id="screen-body">
    <!-- 告警弹窗 -->
    <transition name="alert-slide">
      <div v-if="showAlert" class="alert-popup">
        <div class="alert-top-title">
          <span class="alert-status">{{ t('home.alert') }}</span>
          <div class="alert-name">{{ resolveResourceAlgorithmName(currentSocketData) }}</div>
          <span class="alert-dismiss-hint">{{ t('event.autoDismiss') }}</span>
        </div>
        
        <div class="alert-body">
          <div class="alert-left">
            <div v-if="checkPropertyKey(currentSocketData, 'recognition') && currentSocketData.property.recognition.matchDegree != '-1'" class="warn-two-body">
              <div class="event-image-container">
                <div class="event-image-item">
                  <el-image :src="currentSocketData.detectedPicture" fit="contain">
                    <template #error>
                      <div class="image-slot"><img src="@/assets/error-image.png"></div>
                    </template>
                  </el-image>
                  <span class="image-label">{{ t('event.captureImage') }}</span>
                </div>
                <div class="event-image-item">
                  <el-image :src="currentSocketData.property.recognition.LibImage" fit="contain">
                    <template #error>
                      <div class="image-slot"><img src="@/assets/error-image.png"></div>
                    </template>
                  </el-image>
                  <span class="image-label">{{ t('event.baseImage') }}</span>
                </div>
              </div>

              <div class="match-info">
                <span class="match-name">{{ currentSocketData.property.recognition.matchName }}</span>
                <span class="match-score">{{ formatSimilarity(currentSocketData.property.recognition.matchDegree) }}</span>
              </div>
            </div>
            
            <div v-else class="warn-one-body">
              <el-image :src="currentSocketData.fullPicture" fit="contain">
                <template #error>
                  <div class="image-slot"><img src="@/assets/error-image.png"></div>
                </template>
              </el-image>
            </div>
          </div>

          <div class="alert-right">
            <div class="info-item">
              <div class="info-label">{{ t('event.alarmLocation') }}</div>
              <div class="info-value">{{ currentSocketData.channelName }}</div>
            </div>
            <div class="info-item">
              <div class="info-label">{{ t('event.alarmTime') }}</div>
              <div class="info-value">{{ dateFormat(currentSocketData.timestamp) }}</div>
            </div>
          </div>
        </div>
      </div>
    </transition>
    <div class="header">
      <div class="title">{{ t('nav.liveDisplay') }}</div>
      <div class="screen-control">
        <button type="button" class="screen-btn" :class="{ 'is-active': screenType === 1 }" :aria-pressed="screenType === 1" @click="switchScreen(1)">{{ t('event.oneScreen') }}</button>
        <button type="button" class="screen-btn" :class="{ 'is-active': screenType === 4 }" :aria-pressed="screenType === 4" @click="switchScreen(4)">{{ t('event.fourScreens') }}</button>
      </div>
      <div class="time">{{ currentTime }}</div>
      <div class="right-tools">
        <ThemeSwitcher />
        <button class="header-btn" @click="proxy.$router.push('/account')">{{ profile?.name || profile?.account }}</button>
        <button type="button" v-if="profile?.account === 'admin'" class="header-btn" @click="handleSettingClick"><el-icon><Setting /></el-icon>{{ t('action.settings') }}</button>
        <button type="button" class="header-btn" @click="toggleFullScreen"><el-icon><FullScreen /></el-icon>{{ isFullScreen ? t('event.exitFullscreen') : t('event.fullscreen') }}</button>
        <button type="button" class="header-btn" @click="exitFullScreen"><el-icon><Back /></el-icon>{{ t('action.goBack') }}</button>
      </div>
    </div>

    <div class="content">
      <div class="left-panel">
        <!-- 摄像机列表 -->
        <div ref="selectAreaEl" class="select-area" :class="{ 'expanded': cameraDrawerVisible }">
          <div v-if="cameraDrawerVisible" class="camera-list-wrap">
            <div class="title">
              <span>{{ t('event.channelList') }}</span>
              <button type="button" class="panel-icon" :title="t('action.refresh')" :aria-label="t('action.refresh')" @click="refreshCameraList"><el-icon><Refresh /></el-icon></button>
            </div>
            <div class="exseach">
              <el-input size="small" :placeholder="t('event.searchKeyword')" maxlength="32" v-model="cameraFilterText">
                <template #prefix>
                  <el-icon><Search /></el-icon>
                </template>
              </el-input>
              <div class="tree-body">
                <el-tree id="onboarding-camera-tree" ref="tree" class="filter-tree" :data="camearList" :highlight-current="true" node-key="id" default-expand-all :filter-node-method="filterNode">
                  <template #default="{ data }">
                    <div class="custom-tree-node" :class="{ 'is-assigned': visiblePreviewWindows[data.id]?.length, 'is-active-preview': data.id && data.id === playedCameraList[currentSelectedIndex]?.id }" @dblclick="handleCameraNodeClick(data)">
                      <div v-if="data.labelI18nKey === 'common.all'" class="channel-group">
                        <span>{{ nodeLabel(data) }}</span>
                        <span class="channel-count">{{ data.children?.length || 0 }}</span>
                      </div>
                      <template v-else>
                        <span class="channel-symbol" aria-hidden="true"><el-icon><VideoCamera /></el-icon></span>
                        <div class="channel-copy">
                          <div class="channel-name" :title="nodeLabel(data)">{{ nodeLabel(data) }}</div>
                          <div class="channel-meta">
                            <div class="channel-state" :class="'is-' + channelDisplayStatus(data).tone" :title="t(channelDisplayStatus(data).label)">
                              <span class="status-dot" aria-hidden="true"></span>
                              <span>{{ t(channelDisplayStatus(data).label) }}</span>
                            </div>
                          </div>
                        </div>
                        <span v-if="visiblePreviewWindows[data.id]?.length" class="channel-window" :title="t('event.previewWindows', { windows: visiblePreviewWindows[data.id].join(' / ') })" :aria-label="t('event.previewWindows', { windows: visiblePreviewWindows[data.id].join(' / ') })">
                          <el-icon aria-hidden="true"><Monitor /></el-icon>
                          <span aria-hidden="true">{{ visiblePreviewWindows[data.id].join('/') }}</span>
                        </span>
                      </template>
                    </div>
                  </template>
                </el-tree>
              </div>
            </div>
            <div class="channel-list-hint">{{ t('event.openChannelHint') }}</div>
          </div>
          <button id="onboarding-camera-toggle" type="button" class="select-area-tools panel-icon" :title="t(cameraDrawerVisible ? 'action.collapse' : 'event.channelList')" :aria-label="t(cameraDrawerVisible ? 'action.collapse' : 'event.channelList')" :aria-expanded="cameraDrawerVisible" @click.stop="toggleCameraDrawer">
            <el-icon><ArrowLeft v-if="cameraDrawerVisible" /><VideoCamera v-else /></el-icon>
          </button>
        </div>

        <!-- 摄像机播放窗口 -->
        <div class="video-grid">
          <div class="video-wall" :class="'grid-' + screenType">
            <!-- 当screenType为1时，只渲染当前选中的窗口 -->
            <div v-if="screenType === 1" class="video-item video-active video-one">
              <flv v-if="playedCameraList[currentSelectedIndex].id" v-model:fitMode="windowFitModes[currentSelectedIndex]" :channelId="playedCameraList[currentSelectedIndex].id" :runAlgorithmId="playedCameraList[currentSelectedIndex].runAlgorithmId" :taskList="playedCameraList[currentSelectedIndex].taskList" :cameraName="playedCameraList[currentSelectedIndex].name" :index="currentSelectedIndex" :isFullScreen="isVideoFullScreen" @refresh-tasks="refreshCameraList" @runAlgorithmIdChange="handleRunAlgorithmIdChange" @stop="handleCameraClose" @fullScreen="handleVideoFullScreen(currentSelectedIndex)"></flv>
              <div class="no-camera" v-else>
                <el-icon class="empty-camera-icon" aria-hidden="true"><VideoCamera /></el-icon>
                <span>{{ t('event.noVideoSignal') }}</span>
              </div>
            </div>
            <!-- 当screenType为4时，渲染所有四个窗口 -->
            <div v-else v-for="(n,cameraIndex) in screenType" :key="n" class="video-item" :class="{'video-active': cameraIndex === currentSelectedIndex, 'video-one': (cameraIndex === currentSelectedIndex) && (isVideoFullScreen !== null)}" @click="currentSelectedIndex = cameraIndex">
              <flv v-if="playedCameraList[cameraIndex].id" v-model:fitMode="windowFitModes[cameraIndex]" :channelId="playedCameraList[cameraIndex].id" :runAlgorithmId="playedCameraList[cameraIndex].runAlgorithmId" :taskList="playedCameraList[cameraIndex].taskList" :cameraName="playedCameraList[cameraIndex].name" :index="cameraIndex" :isFullScreen="(cameraIndex === currentSelectedIndex) ? isVideoFullScreen : null" @refresh-tasks="refreshCameraList" @runAlgorithmIdChange="handleRunAlgorithmIdChange" @stop="handleCameraClose" @fullScreen="handleVideoFullScreen(cameraIndex)"></flv>
              <div class="no-camera" v-else>
                <el-icon class="empty-camera-icon" aria-hidden="true"><VideoCamera /></el-icon>
                <span>{{ t('event.noVideoSignal') }}</span>
              </div>
            </div>
          </div>
        </div>

      </div>

      <div class="right-panel" :class="{ 'expanded': recordDrawerVisible }">
        <button type="button" class="record-toggle panel-icon" :title="t(recordDrawerVisible ? 'action.collapse' : 'event.eventRecords')" :aria-label="t(recordDrawerVisible ? 'action.collapse' : 'event.eventRecords')" :aria-expanded="recordDrawerVisible" @click="recordDrawerVisible = !recordDrawerVisible">
          <el-icon><ArrowRight v-if="recordDrawerVisible" /><Bell v-else /></el-icon>
        </button>
        <div v-show="recordDrawerVisible" class="record-body">
          <div class="record-header">
            <span>{{ t('event.eventRecords') }}
              <button type="button" class="panel-icon" :title="t('action.refresh')" :aria-label="t('action.refresh')" @click="queryWarnRecord"><el-icon><Refresh /></el-icon></button>
            </span>
            <span class="today-count">{{ t('event.todayAlarmCount', { n: alarmCount }) }}</span>
          </div>
          <div class="record-scope">{{ t('event.allChannelEvents') }}</div>
          <div class="record-search">
            <TreeSelect class="tree-select" :treeData="algorithmInfoList" v-model="selectedAlgorithmList" :placeholder="t('event.filterSceneTasks')" :aria-label="t('event.filterSceneTasks')" />
            <el-button size="small" :title="t('action.search')" :aria-label="t('action.search')" @click="searchRecord">
              <el-icon><Search /></el-icon>
            </el-button>
          </div>
          <div class="record-content">
            <template v-if="eventList.length > 0">
              <template v-for="(event, index) in eventList" :key="index">
              <div v-if="dateFormat(event.timestamp) && (index === 0 || dateFormat(event.timestamp).slice(0, 10) !== dateFormat(eventList[index - 1].timestamp).slice(0, 10))" class="event-date">{{ dateFormat(event.timestamp).slice(0, 10) }}</div>
              <div class="event-item" :class="{ 'has-comparison': checkPropertyKey(event, 'recognition') && event.property.recognition.matchDegree != '-1' }" @click="eventDetail(event)">
                <div v-if="checkPropertyKey(event,'recognition') && event.property.recognition.matchDegree != '-1'" class="event-image2">
                  <div class="event-image2-body">
                    <el-image :src="event.detectedPicture" fit="contain">
                      <template #error>
                        <div class="image-slot">
                          <img src="@/assets/error-image.png">
                        </div>
                      </template>
                    </el-image>
                    <span>{{ t('event.captureImage') }}</span>
                  </div>

                  <div class="event-image2-body">
                    <el-image :src="event.property.recognition.LibImage" fit="contain">
                      <template #error>
                        <div class="image-slot">
                          <img src="@/assets/error-image.png">
                        </div>
                      </template>
                    </el-image>
                    <span>{{ t('event.baseImage') }}</span>
                  </div>

                  <div class="match-div" v-if="event.property.recognition.matchName && event.property.recognition.matchDegree != '-1'">
                    {{ event.property.recognition.matchName }}
                    {{ formatSimilarity(event.property.recognition.matchDegree) }}
                  </div>
                </div>
                <div v-else class="event-image">
                  <el-image :src="event.fullPicture" fit="contain">
                    <template #error>
                      <div class="image-slot">
                        <img src="@/assets/error-image.png">
                      </div>
                    </template>
                  </el-image>
                </div>
                <div class="event-info">
                  <div class="event-name" :title="resolveResourceAlgorithmName(event)">{{ resolveResourceAlgorithmName(event) }}</div>
                  <div class="event-channel" :title="event.channelName">{{ t('home.channel') }}{{ localeColon }}{{ event.channelName }}</div>
                  <div class="event-time" :title="dateFormat(event.timestamp)">{{ dateFormat(event.timestamp).slice(11) }}</div>
                </div>
              </div>
              </template>
            </template>
            <template v-else>
              <div class="empty-body">
                <el-empty :image-size="80"></el-empty>
              </div>
            </template>
          </div>
        </div>
      </div>
    </div>

    <el-dialog class="tip-dialog" :title="t('action.settings')" v-model="settingDialogVisible" center width="500px">
      <div class="tip-content">
        <el-form :model="settingForm" :rules="settingRules" ref="settingFormRef" label-position="right" label-width="180px">
          <el-form-item>
            <template #label>
              <span style="color: var(--text-primary); font-weight: 500;">{{ t('event.alarmPopup') }}</span>
            </template>
            <el-switch size="small" v-model="settingForm.popUpSwitch" :active-value="1" :inactive-value="0"></el-switch>
          </el-form-item>
          <el-form-item>
            <template #label>
              <span style="color: var(--text-primary); font-weight: 500;">{{ t('event.alarmSound') }}</span>
            </template>
            <el-switch size="small" v-model="settingForm.audioPlay" :active-value="1" :inactive-value="0"></el-switch>
          </el-form-item>
          <el-form-item :label="t('event.popupDurationSeconds')" prop="popUpDuration">
            <template #label>
              <span style="color: var(--text-primary); font-weight: 500; display:inline-block;">
                {{ t('event.popupDurationSeconds') }}
                <el-tooltip effect="dark" :content="t('event.popupDurationTip')" placement="top">
                  <i class='el-icon-question' />
                </el-tooltip>
              </span>
            </template>
            <el-input v-model="settingForm.popUpDuration" class="form-content" @input="(e)=>handleInput(e, 'popUpDuration')" size="small"></el-input>
          </el-form-item>
        </el-form>
      </div>
      <template #footer>
        <div class="dialog-footer">
          <el-button type="primary" @click="saveSettingClick" size="small">{{ t('action.save') }}</el-button>
          <el-button @click="settingDialogVisible = false" size="small">{{ t('action.cancel') }}</el-button>
        </div>
      </template>
    </el-dialog>

    <detail-dialog v-model:visible="detailDialogVisible" :detailData="detailData" />
    <capture-dialog v-model:visible="captureDialogVisible" :detailData="detailData" />
    <audio ref="audio" :src="beepOgg"></audio>
  </div>
</template>
<script setup>
import { profile } from '@/utils/accountAccess'
import { computed, ref, watch, onMounted, onBeforeUnmount, getCurrentInstance } from 'vue'
import beepOgg from '@/assets/beep.ogg'
import { Search, Setting, FullScreen, Back, Refresh, ArrowLeft, ArrowRight, VideoCamera, Monitor, Bell } from '@element-plus/icons-vue'
import flv from '../components/flvVideo.vue'
import ThemeSwitcher from '@/components/ThemeSwitcher.vue'
import DetailDialog from '../components/detailDialog.vue'
import CaptureDialog from '../components/captureDialog.vue'
import moment from 'moment'
import TreeSelect from '../components/TreeSelect.vue'
import { t, localeColon, currentLocale } from '@/i18n'
import { resolveResourceAlgorithmName } from '@/utils/i18nResource'
import { formatSimilarity } from '@/utils/format'

const { proxy } = getCurrentInstance()
const $API = proxy.$API

// Refs
const contentBox = ref(null)
const tree = ref(null)
const settingFormRef = ref(null)
const audio = ref(null)
const selectAreaEl = ref(null)

// Data
const currentTime = ref('')
const screenType = ref(4)
const windowFitModes = ref(['contain', 'contain', 'contain', 'contain'])
const alarmCount = ref(0)
const eventList = ref([])
const rawAlgorithmList = ref([])
const cameraDrawerVisible = ref(false)
const recordDrawerVisible = ref(true)
const settingDialogVisible = ref(false)
const cameraFilterText = ref('')
const camearList = ref([])
const emptyWindow = () => ({
  id: '',
  name: '',
  taskList: [],
  runAlgorithmId: ''
})
const playedCameraList = ref(Array.from({ length: 4 }, emptyWindow))
let layoutRestored = false
let refreshingCameras = false
let cameraRefreshTimer = null
const currentSelectedIndex = ref(0)
const isVideoFullScreen = ref(null)
const detailDialogVisible = ref(false)
const captureDialogVisible = ref(false)
const showAlert = ref(false)
const alertTimer = ref(null)
const alertEnterTimer = ref(null)
const alertExitTimer = ref(null)
const socket = ref(null)
const socketTimer = ref(null)
const reconnectTimer = ref(null)
const timeInterval = ref(null)
const isDestroyed = ref(false)
const settingForm = ref({
  popUpSwitch: 1,
  audioPlay: 1,
  popUpDuration: 2
})
const realSettingForm = ref({
  popUpSwitch: 1,
  audioPlay: 1,
  popUpDuration: 2
})
const isFullScreen = ref(false)
const algorithmInfoList = ref([])
const algorithmCategoryList = [
  { labelI18nKey: 'event.categoryFaceBody', value: '1' },
  { labelI18nKey: 'event.categoryDetection', value: '2' },
  { labelI18nKey: 'event.categoryDetection', value: '3' },
  { labelI18nKey: 'event.categoryCounting', value: '8' },
  { labelI18nKey: 'event.categoryCounting', value: '9' },
  { labelI18nKey: 'event.categoryVehicle', value: '10' },
  { labelI18nKey: 'event.categoryCounting', value: '11' }
]
const selectedAlgorithmList = ref([])
const detailData = ref({})
const currentSocketData = ref({})
const audioUnlocked = ref(false)
const ALERT_ENTER_DELAY_MS = 50
const ALERT_EXIT_DELAY_MS = 500
let alertAnimationFrame = null

const clearAlertTimers = () => {
  if (alertAnimationFrame !== null) {
    cancelAnimationFrame(alertAnimationFrame)
    alertAnimationFrame = null
  }
  const timers = [alertTimer, alertEnterTimer, alertExitTimer]
  timers.forEach((timer) => {
    if (timer.value) {
      clearTimeout(timer.value)
      timer.value = null
    }
  })
}

const scheduleAlertDismiss = () => {
  alertTimer.value = setTimeout(() => {
    alertTimer.value = null
    alertExitTimer.value = setTimeout(() => {
      alertExitTimer.value = null
      showAlert.value = false
    }, ALERT_EXIT_DELAY_MS)
  }, realSettingForm.value.popUpDuration * 1000)
}

// Validation
const validatePopUpDuration = (rule, value, callback) => {
  if (Number(value) < 1 || Number(value) > 30) {
    callback(new Error(t('event.popupDurationRangeError')))
  } else {
    callback()
  }
}

const settingRules = {
  popUpDuration: [
    { required: true, message: t('event.enterPopupDuration'), trigger: 'blur' },
    {
      validator: validatePopUpDuration,
      message: t('event.popupDurationRangeError'),
      trigger: 'blur'
    }
  ]
}

// Watchers
watch(cameraFilterText, (val) => {
  tree.value.filter(val)
})

// Only the window assignment and overlay choice belong to the saved layout.
watch(
  () => JSON.stringify(playedCameraList.value.map(({ id, runAlgorithmId }) => ({ id, runAlgorithmId }))),
  (layout) => localStorage.setItem('playedCameraList', layout)
)

// Methods
const dateFormat = (value) => {
  if (!value) return ''
  return moment(Number(value)).format('YYYY-MM-DD HH:mm:ss')
}

const nodeLabel = (data) => {
  return data?.labelI18nKey ? t(data.labelI18nKey) : data?.label
}

// Window badges describe the visible layout, not transport or decoder health.
const visiblePreviewWindows = computed(() => {
  const windows = Object.create(null)
  playedCameraList.value.forEach((camera, index) => {
    if (!camera.id || (screenType.value === 1 && index !== currentSelectedIndex.value)) return
    const id = String(camera.id)
    if (!windows[id]) windows[id] = []
    windows[id].push(index + 1)
  })
  return windows
})

// Presentation only: retain the existing channel-open eligibility checks.
const channelDisplayStatus = (channel) => {
  if (Number(channel.channelType) === 3) return { label: 'glossary.offlineVideo', tone: 'local' }
  if (Number(channel.status) === 1) return { label: 'status.online', tone: 'online' }
  if (Number(channel.status) === 2) return { label: 'status.validationError', tone: 'warning' }
  if (Number(channel.status) === 3) return { label: 'status.unsupportedResolution', tone: 'warning' }
  return { label: 'status.offline', tone: 'offline' }
}

const handleFullScreenChange = () => {
  isFullScreen.value =
    !!document.fullscreenElement ||
    !!document.webkitFullscreenElement ||
    !!document.mozFullScreenElement
}

const handleFullScreen = async () => {
  const dom = document.body
  try {
    if (dom.requestFullscreen) {
      await dom.requestFullscreen()
    } else if (dom.mozRequestFullScreen) {
      await dom.mozRequestFullScreen()
    } else if (dom.webkitRequestFullScreen) {
      await dom.webkitRequestFullScreen()
    } else {
      return false
    }
    return true
  } catch {
    return false
  }
}

const handleExitFullScreen = async () => {
  // 检查是否处于全屏状态
  if (!document.fullscreenElement && 
      !document.webkitFullscreenElement && 
      !document.mozFullScreenElement) {
    return
  }

  const dom = document
  try {
    if (dom.exitFullscreen) {
      await dom.exitFullscreen()
    } else if (dom.mozCancelFullScreen) {
      await dom.mozCancelFullScreen()
    } else if (dom.webkitCancelFullScreen) {
      await dom.webkitCancelFullScreen()
    }
    return true
  } catch {
    return false
  }
}

const queryPopUpParam = () => {
  $API.queryPopUpParam({}).then((res) => {
    const { resData } = res
    settingForm.value = {
      popUpSwitch: resData.popUpSwitch,
      audioPlay: resData.audioPlay,
      popUpDuration: resData.popUpDuration
    }
    realSettingForm.value = { ...settingForm.value }
    initsocketUrl()
  })
}

const toggleFullScreen = async () => {
  if (!isFullScreen.value) {
    await handleFullScreen()
  } else {
    await handleExitFullScreen()
  }
}

const exitFullScreen = async () => {
  await handleExitFullScreen()
  proxy.$router.back()
}

const toggleCameraDrawer = () => {
  cameraDrawerVisible.value = !cameraDrawerVisible.value
}

// 点击通道列表以外的区域时自动收起
const handleClickOutside = (e) => {
  if (cameraDrawerVisible.value && selectAreaEl.value && !selectAreaEl.value.contains(e.target)) {
    cameraDrawerVisible.value = false
  }
}

const updateTime = () => {
  const now = new Date()
  const year = now.getFullYear()
  const month = (now.getMonth() + 1).toString().padStart(2, '0')
  const day = now.getDate().toString().padStart(2, '0')
  const hours = now.getHours().toString().padStart(2, '0')
  const minutes = now.getMinutes().toString().padStart(2, '0')
  const seconds = now.getSeconds().toString().padStart(2, '0')
  currentTime.value = `${year}-${month}-${day} ${hours}:${minutes}:${seconds}`
}

const switchScreen = (type) => {
  const prevSelectedIndex = currentSelectedIndex.value
  screenType.value = type
  currentSelectedIndex.value = prevSelectedIndex
  localStorage.setItem(
    'screenStatus',
    JSON.stringify({
      screenType: screenType.value,
      currentSelectedIndex: currentSelectedIndex.value
    })
  )
  isVideoFullScreen.value = null
}

const handleCameraClose = (index) => {
  playedCameraList.value[index] = emptyWindow()
  isVideoFullScreen.value = null
}

const handleVideoFullScreen = (index) => {
  currentSelectedIndex.value = index
  if (isVideoFullScreen.value === null) {
    isVideoFullScreen.value = index
  } else {
    isVideoFullScreen.value = null
  }
}

const getDefaultOverlayAlgorithmId = (taskList) => {
  const enabledTasks = Array.isArray(taskList)
    ? taskList.filter((task) => task.enableStatus == 1)
    : []
  return enabledTasks.length === 1
    ? String(enabledTasks[0].algorithmId || '')
    : ''
}

const handleCameraNodeClick = (node) => {
  if (node.labelI18nKey === 'common.all' || node.label === '全部') return
  if (node.channelType == 0 && node.status == 0)
    return proxy.$message.error(t('event.cameraOffline'))
  cameraDrawerVisible.value = false
  playedCameraList.value[currentSelectedIndex.value] = {
    id: node.id,
    name: node.label,
    taskList: node.taskList,
    // A single enabled task is unambiguous: request its OSD stream directly
    // instead of opening a raw player only to tear it down immediately.
    runAlgorithmId: getDefaultOverlayAlgorithmId(node.taskList)
  }

  if (screenType.value == 1) return
  if (currentSelectedIndex.value >= 3) {
    const zeroIndex = playedCameraList.value.findIndex(
      (item) => item.id == ''
    )
    if (zeroIndex !== -1) {
      currentSelectedIndex.value = zeroIndex
    }
  } else {
    currentSelectedIndex.value++
  }
}

const handleSettingClick = () => {
  unlockAudio()
  clearAlertTimers()
  showAlert.value = false
  settingForm.value = { ...realSettingForm.value }
  settingFormRef.value && settingFormRef.value.clearValidate()
  settingDialogVisible.value = true
}

const handleInput = (val, key) => {
  settingForm.value[key] = val.replace(/[^\d]/g, '')
}

const filterNode = (value, data) => {
  if (!value) return true
  return data.label.indexOf(value) !== -1
}

const readSavedLayout = (key) => {
  try {
    return JSON.parse(localStorage.getItem(key))
  } catch {
    return null
  }
}

const getInitialAssignments = (camerasById) => {
  const cached = readSavedLayout('playedCameraList')
  const assignments = Array.isArray(cached) ? cached : [...playedCameraList.value]
  // The home page can request a particular preview on entry.
  const query = proxy.$route?.query || {}
  const single = (value) => Array.isArray(value) ? value[0] : value
  const channelId = single(query.channelId)
  if (channelId && camerasById.has(String(channelId))) {
    assignments[0] = { id: channelId, runAlgorithmId: single(query.algorithmId) }
    currentSelectedIndex.value = 0
  }
  return assignments
}

const refreshCameraList = async () => {
  if (refreshingCameras || isDestroyed.value) return
  refreshingCameras = true
  try {
    const { resData } = await $API.getChannelList({ pageNum: 1, pageSize: 1000 })
    if (isDestroyed.value || !Array.isArray(resData?.rows)) return
    const cameras = resData.rows.map((row) => ({
      id: row.videoChannelId,
      label: row.channelName,
      status: row.channelStatus,
      channelType: row.channelType,
      taskList: Array.isArray(row.taskList) ? row.taskList : []
    }))
    camearList.value = [{ id: -1, labelI18nKey: 'common.all', children: cameras }]
    const camerasById = new Map(cameras.map(camera => [String(camera.id), camera]))
    // Reconcile the current layout on later requests, including edits made during the fetch.
    const assignments = layoutRestored ? playedCameraList.value : getInitialAssignments(camerasById)
    layoutRestored = true
    playedCameraList.value = playedCameraList.value.map((slot, index) => {
      const assignment = assignments[index]
      const camera = camerasById.get(String(assignment?.id ?? ''))
      if (!camera) {
        // An unlisted channel may still exist on a later page.
        return slot.id && !(resData.total > cameras.length) ? emptyWindow() : slot
      }
      const selected = String(assignment.runAlgorithmId ?? '')
      const enabled = camera.taskList.some(task => task.enableStatus == 1 && String(task.algorithmId) === selected)
      return {
        id: camera.id,
        name: camera.label,
        taskList: camera.taskList,
        runAlgorithmId: enabled ? selected : ''
      }
    })
  } catch (error) {
    console.warn('[Live display] Could not refresh channels', error)
  } finally {
    refreshingCameras = false
  }
}

const refreshVisibleCameras = () => {
  if (!document.hidden && (!layoutRestored || playedCameraList.value.some(slot => slot.id))) {
    void refreshCameraList()
  }
}

const handleRunAlgorithmIdChange = (obj) => {
  playedCameraList.value[obj.index] = {
    ...playedCameraList.value[obj.index],
    id: obj.channelId,
    runAlgorithmId: obj.runAlgorithmId
  }
}

const searchRecord = () => {
  queryWarnRecord()
}

const queryWarnRecord = () => {
  const params = {
    timeBegin: moment().startOf('day').valueOf(),
    timeEnd: moment().endOf('day').valueOf(),
    algorithmCodes:
      selectedAlgorithmList.value.length > 0
        ? selectedAlgorithmList.value
        : [],
    categorys: [],
    pageNum: 1,
    pageSize: 20
  }
  $API.boxQueryEvent(params).then((res) => {
    const { resData } = res
    eventList.value = resData.rows || []
    eventList.value.forEach((item) => {
      if (item?.property) {
        item.property = JSON.parse(item.property)
      }
    })
    alarmCount.value = resData?.total || 0
  })
}

const updateAlgorithmInfoList = () => {
  const algorithmList = rawAlgorithmList.value
  const groupedByLabel = {}
  algorithmList.forEach((item) => {
    const categoryInfo = algorithmCategoryList.find(
      (c) => c.value === String(item.algorithmCategory)
    )
    const groupLabel = categoryInfo ? t(categoryInfo.labelI18nKey) : t('event.categoryWithValue', { value: item.algorithmCategory })
    if (!groupedByLabel[groupLabel]) {
      groupedByLabel[groupLabel] = []
    }
    groupedByLabel[groupLabel].push(item)
  })

  const newAlgorithmList = Object.entries(groupedByLabel).map(
    ([label, items]) => {
      return {
        label,
        children: items.map((item) => ({
          label: resolveResourceAlgorithmName(item),
          id: item.algorithmId
        }))
      }
    }
  )
  if (newAlgorithmList.length > 0) {
    algorithmInfoList.value = [
      {
        labelI18nKey: 'common.all',
        id: '',
        children: newAlgorithmList
      }
    ]
  }
}

const getAlgorithmInfo = () => {
  const params = {
    pageNum: 1,
    pageSize: 1000
  }
  $API.algorithmInquire(params).then((res) => {
    const { resData } = res
    rawAlgorithmList.value = resData.rows || []
    updateAlgorithmInfoList()
  })
}

// 监听语言切换，更新搜索面板的过滤算法列表
watch(currentLocale, () => {
  updateAlgorithmInfoList()
})

const eventDetail = (event) => {
  if (showAlert.value) return
  detailData.value = event
  if (event.category == '1') {
    captureDialogVisible.value = true
  } else {
    detailDialogVisible.value = true
  }
}

const initsocketUrl = () => {
  const socketUrl = $API.bigScreenWs()
  socket.value = new WebSocket(socketUrl)
  socket.value.onopen = openSocket
  socket.value.onerror = onSocketError
  socket.value.onmessage = socketOnMessage
  socket.value.onclose = closeSocket
}

const openSocket = () => {
  socket.value?.send(JSON.stringify({ token: localStorage.getItem('token') }))
  socketTimer.value = setInterval(() => {
    const params = {
      token: localStorage.getItem('token')
    }
    socket.value && socket.value.send(JSON.stringify(params))
  }, 60000)
}

const onSocketError = (err) => {
  console.log('socket错误。。。', err)
}

const closeSocket = () => {
  console.log('socket断开。。。')
  socket.value = null
  socketTimer.value && clearInterval(socketTimer.value)
  reconnectTimer.value && clearTimeout(reconnectTimer.value)
  if (isDestroyed.value) return
  reconnectTimer.value = setTimeout(() => {
    initsocketUrl()
  }, 30000)
}

const saveSettingClick = () => {
  const params = {
    popUpSwitch: settingForm.value.popUpSwitch,
    audioPlay: settingForm.value.audioPlay,
    popUpDuration: Number(settingForm.value.popUpDuration)
  }
  settingFormRef.value.validate().then(() => {
    $API.setPopUpParam(params).then(() => {
      proxy.$message.success(t('common.operationSucceeded'))
      queryPopUpParam()
      settingDialogVisible.value = false
    })
  })
}

const socketOnMessage = (data) => {
  console.log(data,'socket============================');
  currentSocketData.value = JSON.parse(data.data)
//   currentSocketData.value = {
//   "messageId": "17c370ea-1b34-4ef8-a88b-3b6427db25ec",
//   "devId": "",
//   "taskId": "LX0000000212_77777",
//   "videoChannelId": "LX0000000212",
//   "channelName": "挖掘机",
//   "timestamp": "1774367744630",
//   "algorithmId": "77777",
//   "algorithmCode": "77777",
//   "algorithmName": "工程车辆检测",
//   "areaId": "10658d63-45aa-4185-858a-6cb813b403d7",
//   "areaName": "冲冲冲",
//   "orignalPicture": "/event/2026/03/24/17c370ea-1b34-4ef8-a88b-3b6427db25ec_orig.jpg",
//   "fullPicture": "/event/2026/03/24/17c370ea-1b34-4ef8-a88b-3b6427db25ec_full.jpg",
//   "detectedPicture": "/event/2026/03/24/17c370ea-1b34-4ef8-a88b-3b6427db25ec_full.jpg",
//   "video": "",
//   "videostructured": "",
//   "overviewFile": "",
//   "recordId": "",
//   "isRetryMessage": false,
//   "category": "1"
// }


  if (
    selectedAlgorithmList.value.length == 0 ||
    selectedAlgorithmList.value.includes(currentSocketData.value.algorithmId)
  ) {
    if (eventList.value.length >= 20) {
      eventList.value.pop()
    }
    eventList.value.unshift(currentSocketData.value)
  }

  clearAlertTimers()

  if (realSettingForm.value.audioPlay == 1 && audioUnlocked.value) {
    const audioEl = audio.value
    if (audioEl) {
      audioEl.currentTime = 0
      audioEl.play()
    }
  }

  if (
    realSettingForm.value.popUpSwitch == 0 ||
    detailDialogVisible.value ||
    settingDialogVisible.value
  )
    return

  if (showAlert.value) {
    scheduleAlertDismiss()
    return
  }

  showAlert.value = true

  alertAnimationFrame = requestAnimationFrame(() => {
    alertAnimationFrame = null
    alertEnterTimer.value = setTimeout(() => {
      alertEnterTimer.value = null
      scheduleAlertDismiss()
    }, ALERT_ENTER_DELAY_MS)
  })
}

const unlockAudio = () => {
  const audioEl = audio.value
  if (audioEl && !audioUnlocked.value) {
    audioEl.muted = true
    audioEl.play().then(() => {
      audioEl.pause()
      audioEl.muted = false
      audioEl.currentTime = 0
      audioUnlocked.value = true
    }).catch(() => {})
  }
  document.removeEventListener('click', unlockAudio)
  document.removeEventListener('touchstart', unlockAudio)
}

const checkPropertyKey = (data, key) => {
  return data?.property?.[key]
}

// Lifecycle
onMounted(() => {
  queryPopUpParam()
  const screen = readSavedLayout('screenStatus')
  if (screen && [1, 4].includes(screen.screenType)) {
    screenType.value = screen.screenType
    const index = Number(screen.currentSelectedIndex)
    currentSelectedIndex.value = Number.isInteger(index) && index >= 0 && index < 4 ? index : 0
  }
  void refreshCameraList()
  cameraRefreshTimer = setInterval(refreshVisibleCameras, 30000)
  document.addEventListener('visibilitychange', refreshVisibleCameras)
  queryWarnRecord()
  getAlgorithmInfo()
  updateTime()
  timeInterval.value = setInterval(updateTime, 1000)

  window.addEventListener('fullscreenchange', handleFullScreenChange)
  window.addEventListener(
    'webkitfullscreenchange',
    handleFullScreenChange
  )
  window.addEventListener('mozfullscreenchange', handleFullScreenChange)

  // Unlock audio on the first user interaction so WebSocket callbacks can play it.
  document.addEventListener('click', unlockAudio)
  document.addEventListener('touchstart', unlockAudio)

  // 点击通道列表外部时自动收起
  document.addEventListener('click', handleClickOutside)
})

onBeforeUnmount(() => {
  clearInterval(cameraRefreshTimer)
  document.removeEventListener('visibilitychange', refreshVisibleCameras)
  clearAlertTimers()
  timeInterval.value && clearInterval(timeInterval.value)
  socketTimer.value && clearInterval(socketTimer.value)
  reconnectTimer.value && clearTimeout(reconnectTimer.value)
  isDestroyed.value = true
  socket.value && socket.value.close()

  // 安全地退出全屏
  if (document.fullscreenElement || 
      document.webkitFullscreenElement || 
      document.mozFullScreenElement) {
    handleExitFullScreen()
  }

  window.removeEventListener('fullscreenchange', handleFullScreenChange)
  window.removeEventListener(
    'webkitfullscreenchange',
    handleFullScreenChange
  )
  window.removeEventListener(
    'mozfullscreenchange',
    handleFullScreenChange
  )
  document.removeEventListener('click', unlockAudio)
  document.removeEventListener('touchstart', unlockAudio)
  document.removeEventListener('click', handleClickOutside)
})
</script>

<style lang="scss" scoped>
.main-body {
  --screen-text: var(--text-primary);
  --screen-muted: var(--text-secondary);
  --screen-border: var(--border-color);
  --screen-accent: var(--primary-color);
  --screen-stage: #171c24;
  position: relative;
  display: flex;
  flex-direction: column;
  width: 100%;
  height: 100vh;
  height: 100dvh;
  overflow: hidden;
  background: var(--bg-primary);
  color: var(--screen-text);
}

button {
  font: inherit;
  cursor: pointer;
}

button:focus-visible {
  outline: 2px solid var(--screen-accent);
  outline-offset: -2px;
}

.header {
  box-sizing: border-box;
  flex: 0 0 auto;
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  min-height: 52px;
  gap: 6px 20px;
  padding: 6px 16px;
  border-bottom: 1px solid var(--screen-border);
  background: var(--bg-white);

  .title {
    min-width: 0;
    max-width: 100%;
    font-size: 19px;
    font-weight: 650;
    letter-spacing: .02em;
  }

  .time {
    margin-left: auto;
    color: var(--screen-muted);
    font-size: 12px;
    font-variant-numeric: tabular-nums;
    white-space: nowrap;
  }
}

.screen-control {
  display: flex;
  flex-shrink: 0;
  gap: 2px;
  padding: 3px;
  border: 1px solid var(--screen-border);
  border-radius: 6px;
  background: var(--bg-primary);
}

.screen-btn {
  min-width: 52px;
  padding: 4px 10px;
  border: 0;
  border-radius: 4px;
  background: transparent;
  color: var(--screen-muted);
  font-size: 12px;
  line-height: 20px;

  &.is-active {
    color: var(--screen-accent);
    background: var(--bg-white);
    box-shadow: inset 0 0 0 1px var(--primary-color);
    font-weight: 600;
  }
}

.right-tools {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  justify-content: flex-end;
  min-width: 0;
  max-width: 100%;
  gap: 4px;
}

.header-btn {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  gap: 6px;
  height: 32px;
  padding: 0 9px;
  border: 0;
  border-radius: 5px;
  background: transparent;
  color: var(--screen-muted);
  white-space: nowrap;
  font-size: 13px;

  .el-icon { font-size: 16px; }
  &:hover { color: var(--screen-text); background: var(--bg-primary); }
}

.content,
.left-panel {
  display: flex;
  flex: 1;
  min-width: 0;
  min-height: 0;
}

.select-area,
.right-panel {
  flex: 0 0 40px;
  position: relative;
  width: 40px;
  min-width: 0;
  min-height: 0;
  background: var(--bg-white);
  overflow: hidden;
  box-sizing: border-box;
}

.select-area {
  border-right: 1px solid var(--screen-border);
  &.expanded { flex-basis: clamp(192px, 15vw, 224px); width: clamp(192px, 15vw, 224px); }
}

.right-panel {
  border-left: 1px solid var(--screen-border);
  &.expanded { flex-basis: clamp(244px, 19vw, 280px); width: clamp(244px, 19vw, 280px); }
}

.panel-icon {
  display: inline-flex;
  align-items: center;
  justify-content: center;
  flex-shrink: 0;
  width: 32px;
  height: 32px;
  padding: 0;
  border: 0;
  border-radius: 5px;
  color: var(--screen-muted);
  background: transparent;
  vertical-align: middle;

  .el-icon { font-size: 17px; }
  &:hover { background: var(--bg-primary); color: var(--screen-accent); }
}

.select-area-tools,
.record-toggle {
  position: absolute;
  top: 6px;
  right: 4px;
  z-index: 1;
}

.camera-list-wrap {
  display: flex;
  flex-direction: column;
  height: 100%;
  min-height: 0;

  > .title {
    display: flex;
    align-items: center;
    justify-content: space-between;
    flex: 0 0 48px;
    padding: 0 40px 0 16px;
    font-size: 14px;
    font-weight: 600;
  }
}

.exseach {
  display: flex;
  flex: 1;
  flex-direction: column;
  min-height: 0;
  padding: 0 10px 6px;

  :deep(.el-input) { flex: 0 0 auto; margin-bottom: 10px; }
  :deep(.el-input__wrapper) { background: var(--bg-white); box-shadow: inset 0 0 0 1px var(--control-border); border-radius: 5px; }
  :deep(.el-input__wrapper.is-focus) { box-shadow: inset 0 0 0 1px var(--screen-accent); }
  :deep(.el-input__inner) { height: 30px; color: var(--screen-text); }

  .tree-body {
    flex: 1;
    min-height: 0;
    overflow: auto;
    scrollbar-width: thin;
  }

  :deep(.el-tree) {
    color: var(--screen-text);
    background: transparent;
    font-size: 13px;
  }

  :deep(.el-tree-node__content) {
    height: 32px;
    border-radius: 5px;
    margin-bottom: 3px;
    &:hover { background: var(--bg-primary); }
  }

  :deep(.el-tree-node__expand-icon) { color: var(--screen-muted); }
  :deep(.el-tree-node__children .el-tree-node__content) { height: 50px; padding-left: 4px !important; padding-right: 4px; border-bottom: 1px solid var(--screen-border); border-radius: 0; margin-bottom: 0; }
  :deep(.el-tree-node__expand-icon.is-leaf) { display: none; }
  :deep(.el-tree-node.is-current > .el-tree-node__content) {
    background: var(--bg-primary);
    box-shadow: inset 0 0 0 1px var(--screen-border);
  }
}

.custom-tree-node {
  position: relative;
  display: flex;
  flex: 1;
  align-items: center;
  gap: 7px;
  min-width: 0;
  height: 100%;
  cursor: pointer;

  .channel-group { display: flex; flex: 1; align-items: center; gap: 8px; color: var(--screen-muted); font-size: 12px; }
  .channel-count { padding: 0 5px; border-radius: 3px; background: var(--bg-primary); font-size: 11px; font-variant-numeric: tabular-nums; }
  .channel-symbol { display: grid; place-items: center; flex: 0 0 24px; height: 28px; color: var(--screen-muted); font-size: 18px; }
  .channel-copy { flex: 1; min-width: 0; }
  .channel-name { overflow: hidden; text-overflow: ellipsis; white-space: nowrap; color: var(--screen-text); font-size: 13px; line-height: 20px; }
  .channel-meta { display: flex; align-items: center; justify-content: space-between; gap: 6px; }
  .channel-state { display: flex; flex: 1; align-items: center; gap: 5px; min-width: 0; color: var(--screen-muted); font-size: 12px; line-height: 16px; }
  .channel-state > span:last-child { overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .status-dot { flex: 0 0 5px; height: 5px; border-radius: 50%; background: var(--text-muted); }
  .is-online .status-dot { background: var(--success-color); }
  .is-warning .status-dot { background: var(--warning-color); }
  .is-local .status-dot { background: transparent; box-shadow: inset 0 0 0 1px var(--text-muted); }
  .channel-window { display: inline-flex; flex: 0 0 auto; align-items: center; gap: 3px; padding: 0 4px; border: 1px solid var(--screen-border); border-radius: 3px; background: var(--bg-primary); color: var(--screen-muted); white-space: nowrap; font-size: 10px; line-height: 14px; font-variant-numeric: tabular-nums; }
  &.is-assigned .channel-symbol { color: var(--screen-accent); }
  &.is-assigned .channel-name { font-weight: 600; }
  &.is-active-preview { background: var(--primary-soft-bg); }
  &.is-active-preview::before { content: ''; position: absolute; left: -4px; top: 0; bottom: 0; width: 3px; background: var(--screen-accent); }
}

.channel-list-hint { flex-shrink: 0; padding: 8px 12px; border-top: 1px solid var(--screen-border); color: var(--screen-muted); font-size: 12px; line-height: 18px; }

.video-grid {
  display: flex;
  flex: 1;
  flex-direction: column;
  min-width: 0;
  min-height: 0;
  padding: 4px;
  background: var(--theme-stage-surround, var(--bg-primary));
  box-sizing: border-box;
}

.video-wall {
  display: grid;
  position: relative;
  flex: 1;
  min-width: 0;
  min-height: 0;
  gap: 4px;
  overflow: hidden;
  &.grid-1 { grid-template-columns: minmax(0, 1fr); grid-template-rows: minmax(0, 1fr); }
  &.grid-4 { grid-template-columns: repeat(2, minmax(0, 1fr)); grid-template-rows: repeat(2, minmax(0, 1fr)); }
}

.video-item {
  position: relative;
  min-width: 0;
  min-height: 0;
  overflow: hidden;
  border: 1px solid #303845;
  border-radius: 5px;
  background: var(--screen-stage);
  box-sizing: border-box;
  color: #bbc3cf;
  font-size: 13px;
}

.video-active { border-color: var(--screen-accent); }

.video-one {
  position: absolute;
  inset: 0;
  z-index: 2;
}

.no-camera {
  display: flex;
  flex-flow: column;
  align-items: center;
  justify-content: center;
  height: 100%;
  background: var(--screen-stage);
  color: #a9b3c2;
  font-size: 13px;

  .empty-camera-icon { margin-bottom: 10px; color: #778393; font-size: 28px; }
}

.record-body {
  display: flex;
  flex-direction: column;
  height: 100%;
  padding: 8px 10px 10px;
  box-sizing: border-box;
}

.record-header {
  display: flex;
  flex-direction: column;
  flex-shrink: 0;
  gap: 2px;
  min-height: 56px;
  padding-right: 30px;
  font-size: 16px;
  font-weight: 600;

  > span:first-child { display: flex; align-items: center; gap: 4px; }
  .today-count { font-size: 12px; font-weight: 400; color: var(--screen-muted); }
}

.record-scope { margin: 2px 0 7px; color: var(--screen-muted); font-size: 12px; line-height: 18px; }

.record-search {
  display: flex;
  flex-shrink: 0;
  gap: 6px;
  :deep(.el-select__wrapper) { --el-border-color: var(--control-border); min-height: 32px; }
  .tree-select { flex: 1; min-width: 0; }
  .el-button { width: 30px; height: 30px; padding: 0; }
}

.record-content {
  flex: 1;
  min-height: 0;
  margin-top: 8px;
  overflow-y: auto;
}

.event-date { padding: 5px 8px; color: var(--screen-muted); background: var(--bg-primary); font-size: 12px; line-height: 20px; font-variant-numeric: tabular-nums; }
.event-date:not(:first-child) { margin-top: 8px; }

.event-item {
  display: grid;
  grid-template-columns: 88px minmax(0, 1fr);
  align-items: center;
  gap: 8px;
  margin: 0;
  padding: 10px 0;
  border-bottom: 1px solid var(--screen-border);
  background: var(--bg-white);
  cursor: pointer;
  &:hover { background: var(--bg-subtle); }
  &:last-child { border-bottom: 0; }
  &.has-comparison { grid-template-columns: minmax(0, 1fr); }
}

.event-image, .event-image2 {
  width: 100%;
  height: 64px;
  background: var(--bg-primary);
  border-radius: 4px;
  overflow: hidden;
}
.event-image2 { height: 132px; }
.event-name { display: -webkit-box; -webkit-box-orient: vertical; -webkit-line-clamp: 2; overflow: hidden; font-weight: 600; font-size: 13px; margin-bottom: 2px; }
.event-channel { overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
.event-time { font-variant-numeric: tabular-nums; }

.event-image :deep(.el-image) { width: 100%; height: 100%; }
.event-image2 { display: flex; position: relative; gap: 6px; }
.event-image2-body {
  position: relative;
  flex: 1;
  min-width: 0;
  height: 100%;
  :deep(.el-image) { width: 100%; height: 100%; }
  span { position: absolute; top: 0; left: 0; padding: 3px 6px; background: #20222dcc; color: #fff; font-size: 11px; }
}
.match-div { position: absolute; bottom: 0; left: 0; right: 0; padding: 6px; background: #20222dcc; color: #fff; font-size: 12px; text-align: center; }
.event-info { min-width: 0; font-size: 12px; line-height: 1.65; color: var(--screen-muted); overflow-wrap: anywhere; }
.event-info > div:first-child { color: var(--screen-text); }
.empty-body { display: flex; justify-content: center; height: 100%; }
.empty-body :deep(.el-empty__description p) { color: var(--screen-muted); }

:deep(.image-slot) { display: flex; align-items: center; justify-content: center; height: 100%; }
:deep(.image-slot img) { max-width: 80%; max-height: 80%; }
.form-content { width: calc(100% - 30px); }

// Image-led layout; alert delivery, timing and sound remain unchanged.
.alert-popup {
  position: fixed;
  top: 50%;
  left: 50%;
  transform: translate(-50%, -50%);
  z-index: 9999;
  display: flex;
  flex-direction: column;
  width: min(760px, calc(100vw - 40px));
  max-height: calc(100dvh - 40px);
  box-sizing: border-box;
  overflow: auto;
  background: var(--bg-white);
  color: var(--screen-text);
  border: 1px solid var(--screen-border);
  border-radius: 8px;
  box-shadow: 0 16px 48px #11182738, 0 2px 8px #11182714;

  .alert-top-title { display: flex; align-items: center; gap: 12px; padding: 16px 20px; border-bottom: 1px solid var(--screen-border); }
  .alert-status { display: inline-flex; align-items: center; flex: 0 0 auto; gap: 6px; padding: 3px 7px; border-radius: 4px; color: var(--danger-color); background: var(--el-color-danger-light-9); font-size: 12px; font-weight: 600; line-height: 18px; }
  .alert-status::before { content: ''; width: 5px; height: 5px; border-radius: 50%; background: currentColor; }
  .alert-name { flex: 1; min-width: 0; font-size: 18px; font-weight: 600; line-height: 1.4; overflow-wrap: anywhere; }
  .alert-dismiss-hint { flex: 0 0 auto; max-width: 100px; color: var(--screen-muted); font-size: 12px; line-height: 18px; }
  .alert-body { display: flex; flex-direction: column; gap: 16px; padding: 16px 20px 18px; }
  .alert-left { min-width: 0; }
  .warn-one-body { width: 100%; aspect-ratio: 16 / 9; max-height: calc(100dvh - 230px); min-height: 120px; background: var(--bg-primary); border: 1px solid var(--screen-border); border-radius: 5px; overflow: hidden; box-sizing: border-box; }
  .warn-one-body :deep(.el-image) { width: 100%; height: 100%; }
  .warn-two-body { display: flex; flex-direction: column; gap: 12px; }
  .event-image-container { display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); gap: 12px; }
  .event-image-item { display: flex; min-width: 0; flex-direction: column; overflow: hidden; text-align: center; border: 1px solid var(--screen-border); border-radius: 5px; background: var(--bg-primary); }
  .event-image-item :deep(.el-image) { width: 100%; height: clamp(120px, 32dvh, 260px); }
  .image-label { padding: 7px 10px; border-top: 1px solid var(--screen-border); color: var(--screen-muted); background: var(--bg-white); font-size: 12px; }
  .match-info { display: flex; justify-content: space-between; gap: 16px; padding: 10px 12px; border: 1px solid var(--screen-border); background: var(--bg-primary); border-radius: 5px; font-size: 14px; }
  .match-name { min-width: 0; overflow-wrap: anywhere; }
  .match-score { color: var(--screen-accent); font-weight: 600; }
  .alert-right { display: grid; grid-template-columns: minmax(0, 1fr) minmax(0, 1fr); gap: 16px; min-width: 0; }
  .info-item { min-width: 0; }
  .info-item + .info-item { padding-left: 20px; border-left: 1px solid var(--screen-border); }
  .info-label { margin-bottom: 4px; color: var(--screen-muted); font-size: 12px; line-height: 18px; }
  .info-value { color: var(--screen-text); font-size: 14px; font-weight: 500; line-height: 22px; overflow-wrap: anywhere; font-variant-numeric: tabular-nums; }
}

.alert-slide-enter-active,
.alert-slide-leave-active { transition: transform .6s ease, opacity .4s ease; }
.alert-slide-enter-from { transform: translate(-150%, -50%); opacity: 0; }
.alert-slide-leave-to { transform: translate(150%, -50%); opacity: 0; }

:deep(.el-dialog) {
  max-width: calc(100vw - 32px);
  background: var(--bg-white);
  border: 1px solid var(--screen-border);
  border-radius: 10px;
  box-shadow: 0 20px 64px #151c3633;
  color: var(--screen-text);
}
:deep(.el-dialog__title) { color: var(--screen-text); font-weight: 600; }
:deep(.el-dialog__body) { color: var(--screen-text); }
:deep(.el-form-item__label) { color: var(--screen-muted); }

@media (max-width: 1080px) {
  .header { gap: 6px 10px; padding: 6px 10px; }
  .header .title { font-size: 17px; }
  .header-btn { padding: 0 6px; }
  .right-panel.expanded { flex-basis: 244px; width: 244px; }
  .select-area.expanded { flex-basis: 192px; width: 192px; }
}

@media (max-width: 800px) {
  .header { flex-wrap: wrap; flex-basis: auto; min-height: 52px; padding: 6px 10px; gap: 6px 12px; }
  .header .time { order: 4; margin-left: 0; }
  .right-tools { margin-left: auto; }
  .right-panel.expanded { flex-basis: 240px; width: 240px; }
  .select-area.expanded { flex-basis: 190px; width: 190px; }
}

@media (max-width: 480px) {
  .alert-popup { width: calc(100vw - 24px); max-height: calc(100dvh - 24px); }
  .alert-popup .alert-top-title { padding: 12px 14px; }
  .alert-popup .alert-body { padding: 14px; gap: 12px; }
  .alert-popup .alert-right { grid-template-columns: minmax(0, 1fr); gap: 10px; }
  .alert-popup .info-item + .info-item { padding: 10px 0 0; border-left: 0; border-top: 1px solid var(--screen-border); }
}
</style>
