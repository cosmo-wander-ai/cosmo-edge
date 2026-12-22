<template>
  <el-dialog v-if="dialogVisible" class="dialogtype ui-admin-dialog ui-scroll-dialog" :title="t('basePic.captureAddTitle')" v-model="dialogVisible" @close="handleClose" width="1046px" center>
    <div class="container">
      <div class="wrap-left">
        <div class="cardleft">
          <!-- 摄像机列表 -->
          <div class="select-area" :class="{ 'expanded': cameraDrawerVisible }">
            <div v-if="cameraDrawerVisible" class="camera-list-wrap">
              <div class="title">
                <span>{{ t('basePic.channelList') }}</span>
              </div>
              <div class="exseach">
                <el-input size="small" :placeholder="t('basePic.searchKeyword')" maxlength="32" v-model="cameraFilterText">
                  <template #suffix>
                    <el-icon><Search /></el-icon>
                  </template>
                </el-input>

                <el-tree ref="treeRef" class="filter-tree" :data="cameraList" :highlight-current="true" node-key="id" default-expand-all :filter-node-method="filterNode">
                  <template #default="{ node, data }">
                    <div class="custom-tree-node" :class="{'padding-left-18': data.id !== -1}" @dblclick="handleCameraNodeClick(data)">
                      <div v-if="data.channelType == 0 && data.status == 0" class="stnode">
                        <img src="@/assets/close-circle.png" />
                        <span>{{ node.label }}</span>
                      </div>
                      <div v-else-if="data.id !== -1" class="stnode">
                        <img src="@/assets/check-circle.png" />
                        <span>{{ node.label }}</span>
                      </div>
                      <div v-else>
                        <span>{{ node.label }}</span>
                      </div>
                    </div>
                  </template>
                </el-tree>
              </div>
            </div>
            <span class="arrow-toggle" :class="{ 'expanded': cameraDrawerVisible }" @click="toggleCameraDrawer">
              <el-icon><DArrowRight /></el-icon>
            </span>
          </div>

          <div class="video-body">
            <div v-if="openImgtable || !channelId" class="nodataImg">
              <svg class="empty-camera-icon" viewBox="0 0 72 72" fill="none" aria-hidden="true"><rect x="15" y="20" width="42" height="30" rx="5" stroke="currentColor" stroke-width="2"/><path d="M27 57h18M36 50v7M29 31l14 10M43 31 29 41" stroke="currentColor" stroke-width="2" stroke-linecap="round"/></svg>
              <p>{{ t('basePic.noCamera') }}</p>
            </div>
            <flv v-else :channelId="channelId" class="flv-body">
              <template v-if="isItemLibrary" #overlay>
                <MVCanvas :width="width" :height="height" :value="allPoints" is-rect @input="allPoints = $event" />
              </template>
            </flv>
          </div>
        </div>

        <div class="capture-btn" :class="{ 'capture-btn-flow': !isItemLibrary }">
          <el-button @click="captureFn" type="primary" size="small" class="ui-secondary-button">{{ t('basePic.capture') }}</el-button>
        </div>
      </div>

      <div class="wrap-right">
        <div class="right-title">{{ isItemLibrary ? t('basePic.itemPhoto') : t('basePic.workClothesPhoto') }}</div>
        <div class="right-content">
          <div v-for="(picture, index) in pictureUrlList" :key="index" class="picture">
            <img src="@/assets/auth_fail.png" class="close" @click="removePicture(index)">
            <img :src="picture.pictureUrl">
          </div>
        </div>
      </div>
    </div>
    <template #footer>
      <div class="dialog-footer footer-btn">
        <el-button @click="handleClose" size="small">{{ t('action.cancel') }}</el-button>
        <el-button type="primary" @click="save" size="small">{{ t('action.save') }}</el-button>
      </div>
    </template>
  </el-dialog>
</template>

<script setup>
import { computed, getCurrentInstance, onBeforeUnmount, ref, watch } from 'vue'
import { DArrowRight, Search } from '@element-plus/icons-vue'
import flv from '@/components/flvjs.vue'
import MVCanvas from '../item/components/mVCanvas.vue'
import { t } from '@/i18n'

const { proxy } = getCurrentInstance()
const props = defineProps({
  visible: Boolean,
  libraryType: {
    type: String,
    required: true,
    validator: value => ['item', 'workClothes'].includes(value)
  },
  libraryId: [String, Number]
})
const emit = defineEmits(['update:visible', 'updateCapture'])

const isItemLibrary = computed(() => props.libraryType === 'item')
const dialogVisible = ref(false)
const treeRef = ref(null)
const cameraFilterText = ref('')
const channelId = ref('')
const openImgtable = ref(true)
const cameraDrawerVisible = ref(false)
const cameraList = ref([])
const pictureUrlList = ref([])
const allPoints = ref([])
const width = 684
const height = 389
const maxPhotos = 5
let pendingCaptures = 0
let previewTimer

const clearPreviewTimer = () => {
  clearTimeout(previewTimer)
  previewTimer = undefined
}

const resetCapture = () => {
  clearPreviewTimer()
  pictureUrlList.value = []
  pendingCaptures = 0
}

const handleClose = () => {
  resetCapture()
  dialogVisible.value = false
  emit('update:visible', false)
}

const filterNode = (value, data) => {
  return !value || data.label.includes(value)
}

const initCameraList = async () => {
  const { resData } = await proxy.$API.getChannelList({ pageNum: 1, pageSize: 1000 })
  const children = resData.rows.map(({ videoChannelId, channelName, channelStatus, channelType }) => ({
    id: videoChannelId,
    label: channelName,
    status: channelStatus,
    channelType
  }))
  cameraList.value = [{ id: -1, label: t('common.all'), children }]
}

const handleCameraNodeClick = (camera) => {
  if (camera.channelType == 0 && camera.status == 0)
    return proxy.$message.error(t('api.cameraOffline'))
  cameraDrawerVisible.value = false
  clearPreviewTimer()
  openImgtable.value = true
  if (camera.status == 1 && camera.id) {
    channelId.value = camera.id
    previewTimer = setTimeout(() => {
      previewTimer = undefined
      openImgtable.value = false
    }, 100)
  }
}

const toggleCameraDrawer = () => {
  cameraDrawerVisible.value = !cameraDrawerVisible.value
}

const getItemRect = () => {
  const [topLeft, topRight, bottomRight] = allPoints.value[0].map(({ x, y }) => ({
    xRatio: +(x / width).toFixed(6),
    yRatio: +(y / height).toFixed(6)
  }))
  return {
    xRatio: topLeft.xRatio,
    yRatio: topLeft.yRatio,
    wRatio: +(topRight.xRatio - topLeft.xRatio).toFixed(6),
    hRatio: +(bottomRight.yRatio - topRight.yRatio).toFixed(6)
  }
}

const captureFn = async () => {
  const pictures = pictureUrlList.value
  if (pictures.length + pendingCaptures >= maxPhotos)
    return proxy.$message.error(t('basePic.maxPhotosWarning'))

  pendingCaptures++
  try {
    const cameraId = channelId.value
    const { resData } = isItemLibrary.value
      ? await proxy.$API.getThingsPicture({ cameraId, rect: getItemRect() })
      : await proxy.$API.getPersonPicture({ cameraId })
    if (pictures === pictureUrlList.value)
      pictures.push({ pictureUrl: resData.pictureUrl, pictureName: '' })
  } finally {
    if (pictures === pictureUrlList.value)
      pendingCaptures--
  }
}

const removePicture = (index) => {
  pictureUrlList.value.splice(index, 1)
}

const save = async () => {
  const pictures = pictureUrlList.value
  if (pictures.length === 0)
    return proxy.$message.warning(t('basePic.addCaptureWarning'))

  if (isItemLibrary.value) {
    await proxy.$API.addLibThings({
      thingsOperation: 1,
      thingsLibId: props.libraryId,
      thingsList: pictures
    })
  } else {
    await proxy.$API.addLibPerson({
      personOperation: 1,
      personLibId: props.libraryId,
      personList: pictures
    })
  }

  if (pictures === pictureUrlList.value) handleClose()
  emit('updateCapture')
  proxy.$message.success(t('common.operationSucceeded'))
}

watch(() => props.visible, (visible) => {
  resetCapture()
  dialogVisible.value = visible
  if (!visible) return

  channelId.value = ''
  initCameraList()
  if (isItemLibrary.value) {
    const left = width / 2 - 100
    const right = width / 2 + 100
    const top = height / 2 - 100
    const bottom = height / 2 + 100
    allPoints.value = [[
      { x: left, y: top },
      { x: right, y: top },
      { x: right, y: bottom },
      { x: left, y: bottom }
    ]]
  }
}, { immediate: true })

watch(cameraFilterText, value => treeRef.value?.filter(value))
onBeforeUnmount(resetCapture)
</script>

<style lang="scss" scoped>
.container {
  margin-bottom: 16px;
  display: flex;
}
.footer-btn {
  display: flex;
  justify-content: center;
}
.wrap-left {
  position: relative;
  width: 704px;
  height: 430px;
  margin-right: 20px;
}
.wrap-right {
  width: 282px;
  .right-title {
    height: 33px;
    line-height: 33px;
    margin-bottom: 18px;
  }
  .right-content {
    display: flex;
    flex-wrap: wrap;
    .picture {
      position: relative;
      width: 120px;
      height: 90px;
      max-width: 100%;
      border: 1px solid var(--border-color);
      border-radius: 4px;
      background: var(--bg-primary);
      margin: 0 10px 16px 0;
      img {
        width: 100%;
        height: 100%;
        object-fit: contain;
      }
      .close {
        position: absolute;
        top: -4px;
        right: -4px;
        width: 14px;
        height: 14px;
        cursor: pointer;
      }
    }
  }
}

// 预览
.empty-camera-icon { width: 72px; height: 72px; color: var(--text-secondary); }
.nodataImg {
  width: 684px;
  height: 389px;
  display: flex;
  justify-content: center;
  flex-direction: column;
  align-items: center;
  img {
    width: 100px;
    height: 90px;
  }
  p {
    margin: 0 0;
    color: var(--text-secondary);
    font-size: 14px;
    letter-spacing: 2px;
    margin-top: 10px;
  }
}

.cardleft {
  position: relative;
  width: 704px;
  height: 391px;
  background: var(--theme-surface, #fff);
  border: 1px solid var(--theme-border, lightgray);
  box-sizing: border-box;
}

.video-body {
  position: absolute;
  top: 0;
  left: 20px;
  width: 684px;
  height: 389px;
  box-sizing: border-box;
}

.capture-btn {
  position: absolute;
  bottom: 0;
  right: 0;
}

.capture-btn-flow {
  position: static;
  float: right;
  margin-top: 15px;
}

.select-area {
  width: 20px;
  position: absolute;
  top: 0;
  height: 100%;
  background: var(--bg-subtle);
  border-right: 1px solid var(--border-color);
  transition: width 0.3s ease;
  z-index: 200;
  padding: 10px;
  color: var(--secondary-color);
  box-sizing: border-box;

  &.expanded {
    width: 200px;
  }

  .arrow-toggle {
    position: absolute;
    top: 50%;
    left: 50%;
    transform: translate(-50%, -50%);
    cursor: pointer;
    transition: all 0.3s ease;
    z-index: 100;

    &.expanded {
      transform: rotate(180deg);
      right: 0;
    }
  }
}

.exseach {
  margin-top: 10px;
  :deep(.el-input) {
    .el-input__inner {
      height: 32px;
      border-radius: 0;
      background: url(@/assets/big_screen_input_bg.png) center no-repeat;
      background-size: 100% 100%;
      color: var(--theme-accent, #94d0ff);
      background-color: initial;
      border: none;
    }
    .el-input__suffix-inner,
    .el-input__inner::placeholder {
      color: var(--theme-accent, #94d0ff);
    }
  }

  .filter-tree {
    margin-top: 20px;
    box-sizing: border-box;
    overflow: scroll;
    max-height: 295px;
  }

  :deep(.el-tree) {
    background: inherit;
    font-size: 14px;
    color: var(--theme-accent, #94d0ff);
  }
}

.custom-tree-node {
  .stnode {
    display: flex;
    align-items: center;
  }

  img {
    margin-right: 5px;
  }

  span {
    display: inline-block;
    width: 120px;
    white-space: nowrap;
    overflow: hidden;
    text-overflow: ellipsis;
  }
}

.filter-tree {
  max-height: 389px;
  overflow-y: scroll;
}

.flv-body {
  :deep(.video-container) {
    width: 100%;
    height: 100%;
  }
  :deep(.video) {
    border-radius: 0;
  }
}

::-webkit-scrollbar {
  width: 8px;
  height: 0px;
}
</style>
