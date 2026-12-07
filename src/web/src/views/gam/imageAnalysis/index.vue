<template>
  <div class="image-analysis-page ui-admin-page">
    <div class="analysis-page-heading">
      <h1>{{ $t('nav.imageAnalysis') }}</h1>
      <p>{{ $t('glossary.imageAnalysisSubtitle') }}</p>
    </div>
    <ol class="analysis-steps" :aria-label="$t('imageAnalysis.workflow')">
      <li v-for="(step, index) in analysisSteps" :key="step" :class="{ 'is-current': analysisStage === index, 'is-past': analysisStage > index }" :aria-current="analysisStage === index ? 'step' : undefined">
        <span class="analysis-step-number">{{ index + 1 }}</span>
        <span>{{ $t(step) }}</span>
      </li>
    </ol>
    <!-- 顶部工具栏 -->
    <div class="toolbar-section">
      <div class="toolbar-left">
        <span class="task-select-label" id="analysis-task-label">{{ $t('event.sceneTask') }}</span>
        <el-select
          v-model="selectedAlgorithm"
          :disabled="analyzing"
          :placeholder="$t('imageAnalysis.selectAlgorithmPlaceholder')"
          filterable
          size="default"
          class="algorithm-select"
          aria-labelledby="analysis-task-label"
          @change="handleAlgorithmChange"
        >
          <el-option
            v-for="item in algorithmList"
            :key="item.algorithmId"
            :label="resolveResourceAlgorithmName(item)"
            :value="item.algorithmId"
          />
        </el-select>
        <el-upload
          v-if="!pairMode"
          ref="uploadRef"
          action="#"
          :auto-upload="false"
          :disabled="analyzing"
          :show-file-list="false"
          :on-change="handleFileChange"
          accept="image/*"
          multiple
        >
          <el-button :icon="Upload">{{ $t('imageAnalysis.uploadImage') }}</el-button>
        </el-upload>
        <el-button
          type="primary"
          :icon="VideoPlay"
          :loading="analyzing"
          :disabled="!selectedAlgorithm || loadingParameters || (pairMode ? !pairFiles.every(Boolean) : uploadedFiles.length === 0)"
          @click="startAnalysis"
        >
          {{ analyzing ? $t('imageAnalysis.analyzing') : $t('imageAnalysis.startAnalysis') }}
        </el-button>
        <el-button
          v-if="pairMode ? pairFiles.some(Boolean) : uploadedFiles.length > 0"
          class="clear-images"
          :icon="Delete"
          :disabled="analyzing"
          @click="clearAll"
        >
          {{ $t('action.clear') }}
        </el-button>
      </div>
      <div class="toolbar-right">
        <el-switch v-model="debugResults" :disabled="analyzing" :active-text="$t('imageAnalysis.debugResults')" />
        <span class="file-count" v-if="pairMode ? pairFiles.some(Boolean) : uploadedFiles.length > 0">
          {{ $t('imageAnalysis.selectedImages', { n: pairMode ? pairFiles.filter(Boolean).length : uploadedFiles.length }) }}
        </span>
      </div>
      <p class="analysis-toolbar-hint">{{ $t('imageAnalysis.workflowHint') }}</p>
    </div>

    <el-collapse v-if="parameterFields.length" class="parameter-panel">
      <el-collapse-item :title="$t('imageAnalysis.parameters')" name="parameters">
        <el-form label-position="top" :disabled="analyzing" class="parameter-grid">
          <el-form-item v-for="field in parameterFields" :key="field.key" :label="resolveI18nText(field)">
            <LibrarySelect
              v-if="getLibraryType(field)"
              v-model="parameterValues[field.key]"
              :type="getLibraryType(field)"
              :disabled="analyzing"
            />
            <el-select v-else-if="field.options?.length" v-model="parameterValues[field.key]" clearable>
              <el-option v-for="option in field.options" :key="option.value" :value="String(option.value)" :label="resolveI18nOptionLabel(option)" />
            </el-select>
            <el-input v-else v-model="parameterValues[field.key]" :placeholder="String(field.defaultValue ?? '')" clearable />
          </el-form-item>
        </el-form>
      </el-collapse-item>
    </el-collapse>
    <PairComparisonPanel v-if="pairMode" :files="pairFiles" :result="pairResult" :error="pairError"
      :busy="analyzing" :debug="debugResults" @file-change="handlePairFileChange" />
    <!-- 内容区域 -->
    <div class="content-section" v-else-if="uploadedFiles.length > 0 || results.length > 0">
      <h2 class="analysis-results-heading">{{ $t('imageAnalysis.results') }}</h2>
      <!-- 图片预览 / 结果网格 -->
      <div class="image-grid">
        <div
          v-for="(item, index) in displayItems"
          :key="index"
          class="image-card"
          :class="{ 'has-result': item.result }"
          role="button"
          tabindex="0"
          :aria-label="`${$t('imageAnalysis.imagePreview')}: ${item.name}`"
          @click="openPreview(index)"
          @keydown.enter="openPreview(index)"
          @keydown.space.prevent="openPreview(index)"
        >
          <div class="image-wrapper">
            <!-- 原始图 -->
            <img
              :src="item.preview"
              class="analysis-image"
              :alt="item.name"
            />
            <!-- Canvas 叠加层：渲染检测框 -->
            <canvas
              v-if="item.result && getTargetCount(item.result) > 0"
              ref="overlayCanvasRefs"
              class="overlay-canvas"
              :data-index="index"
            />
          </div>
          <div class="image-footer">
            <div class="image-name" :title="item.name">{{ item.name }}</div>
            <div class="image-status">
              <span v-if="item.analyzing" class="analysis-status is-analyzing">{{ $t('imageAnalysis.analyzingStatus') }}</span>
              <span v-else-if="item.result?.error" class="analysis-status is-failed">{{ $t('imageAnalysis.failed') }}</span>
              <span v-else-if="item.result" class="analysis-status is-completed">{{ $t('imageAnalysis.completed') }}</span>
              <span v-else class="analysis-status is-pending">{{ $t('imageAnalysis.pending') }}</span>
            </div>
          </div>
          <!-- 结果信息面板 -->
          <div v-if="item.result" class="result-panel">
            <div v-for="output in item.result.outputs || []" :key="output.nodeId" class="result-label">
              {{ output.name || resolveResourceAlgorithmName(selectedAlgorithmInfo) }}: {{ decisionLabel(output.decision) }} ({{ output.matchedCount }})
              <div v-if="output.decision === 'unknown'" class="decision-reason">{{ decisionReason(output) }}</div>
            </div>
            <LibraryMatchResults :targets="getTargets(item.result)" />
            <VlmResults :results="item.result.vlmResults" />
            <!-- 检测类结果 -->
            <div v-if="getTargetCount(item.result) > 0" class="result-section">
              <div class="result-label">{{ $t('imageAnalysis.detectedTargets') }}</div>
              <div class="result-tags">
                <el-tag
                  v-for="(target, tIdx) in getTargets(item.result)"
                  :key="tIdx"
                  size="small"
                  :type="target.bLogicResult ? 'danger' : 'primary'"
                  effect="light"
                  class="target-tag"
                >
                  {{ getTargetLabel(target) }}
                </el-tag>
              </div>
            </div>
            <!-- 无结果 -->
            <div v-else-if="!item.result.vlmResults?.length" class="result-section">
              <div class="result-label empty-result">{{ emptyResultLabel(item.result) }}</div>
            </div>
          </div>
        </div>
      </div>
    </div>

    <!-- 空状态 -->
    <div v-else class="empty-state">
      <el-empty :description="$t('imageAnalysis.emptyDescription')">
        <template #image>
          <div class="empty-icon">
            <svg viewBox="0 0 64 64" fill="none" stroke="currentColor" stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">
              <rect x="7" y="11" width="50" height="42" rx="4" />
              <circle cx="22" cy="25" r="5" />
              <path d="m8 46 15-14 11 10 11-15 11 12" />
            </svg>
          </div>
        </template>
      </el-empty>
    </div>

    <!-- 大图预览弹窗 -->
    <el-dialog
      v-model="previewVisible"
      :title="previewItem?.name || $t('imageAnalysis.imagePreview')"
      width="80%"
      top="5vh"
      class="preview-dialog ui-admin-dialog"
      destroy-on-close
    >
      <div class="preview-body" v-if="previewItem">
        <div class="preview-image-wrap">
          <div class="preview-image-container">
            <img
              ref="previewImageRef"
              :src="previewItem.preview"
              class="preview-image"
              @load="onPreviewImageLoad"
            />
            <canvas
              v-if="previewItem.result && getTargetCount(previewItem.result) > 0"
              ref="previewCanvasRef"
              class="preview-overlay-canvas"
            />
          </div>
        </div>
        <el-alert v-if="previewItem.result?.error" :title="$t('imageAnalysis.failed')" type="error" :closable="false" show-icon />
        <div v-else-if="previewItem.result" class="preview-details">
          <el-descriptions :column="2" border size="small">
            <el-descriptions-item :label="$t('field.algorithmName')">{{ previewItem.result.algorithmCode || resolveResourceAlgorithmName(selectedAlgorithmInfo) }}</el-descriptions-item>
            <el-descriptions-item :label="$t('imageAnalysis.detectionCount')">{{ getTargetCount(previewItem.result) }}</el-descriptions-item>
          </el-descriptions>
          <el-table v-if="previewItem.result.outputs?.length" :data="previewItem.result.outputs" border size="small">
            <el-table-column prop="name" :label="$t('imageAnalysis.workflowResults')" />
            <el-table-column :label="$t('imageAnalysis.logicResult')"><template #default="{ row }">{{ decisionLabel(row.decision) }}</template></el-table-column>
            <el-table-column prop="matchedCount" :label="$t('imageAnalysis.detectionCount')" />
          </el-table>
          <div v-for="output in previewItem.result.outputs || []" :key="output.nodeId">
            <p v-if="output.decision === 'unknown'">{{ decisionReason(output) }}</p>
          </div>
          <LibraryMatchResults :targets="getTargets(previewItem.result)" />
          <VlmResults :results="previewItem.result.vlmResults" />
          <el-collapse v-if="previewItem.result.nodes?.length">
            <el-collapse-item :title="$t('imageAnalysis.executionDetails')" name="trace">
              <pre class="execution-json">{{ JSON.stringify(previewItem.result, null, 2) }}</pre>
            </el-collapse-item>
          </el-collapse>
          <div v-if="getTargetCount(previewItem.result) > 0" class="preview-targets">
            <div class="preview-targets-title">{{ $t('imageAnalysis.detectionDetails') }}</div>
            <el-table :data="getTargets(previewItem.result)" border size="small" max-height="300">
              <el-table-column type="index" label="#" width="50" />
              <el-table-column :label="$t('imageAnalysis.category')" min-width="120">
                <template #default="{ row }">{{ getTargetLabel(row) }}</template>
              </el-table-column>
              <el-table-column :label="$t('imageAnalysis.confidence')" min-width="100">
                <template #default="{ row }">{{ getTargetConfidence(row) }}</template>
              </el-table-column>
              <el-table-column :label="$t('imageAnalysis.position')" min-width="200">
                <template #default="{ row }">
                  <span v-if="row.box">
                    [{{ (row.box.x || 0).toFixed(3) }}, {{ (row.box.y || 0).toFixed(3) }},
                     {{ (row.box.width || 0).toFixed(3) }}, {{ (row.box.height || 0).toFixed(3) }}]
                  </span>
                </template>
              </el-table-column>
              <el-table-column :label="$t('imageAnalysis.logicResult')" width="80">
                <template #default="{ row }">
                  <el-tag :type="row.bLogicResult ? 'danger' : 'success'" size="small">
                    {{ decisionLabel(row.decision) }}
                  </el-tag>
                </template>
              </el-table-column>
              <el-table-column :label="$t('imageAnalysis.featurePreview')" min-width="220">
                <template #default="{ row }">
                  <span v-if="row.featurePreview" class="feature-preview">
                    {{ row.featurePreview }}
                  </span>
                  <span v-else class="feature-preview-empty">-</span>
                </template>
              </el-table-column>
            </el-table>
          </div>
        </div>
      </div>
    </el-dialog>
  </div>
</template>

<script>
export default {
  name: 'ImageAnalysis'
}
</script>

<script setup>
import { ref, computed, getCurrentInstance, nextTick, onUnmounted, onDeactivated, onActivated } from 'vue'
import { t } from '@/i18n'
import { v4 as uuid } from 'uuid'
import { ElMessage } from 'element-plus'
import { Upload, VideoPlay, Delete } from '@element-plus/icons-vue'
import { resolveResourceAlgorithmName, resolveI18nText, resolveI18nOptionLabel } from '@/utils/i18nResource'
import { uploadFileInChunks, UploadPurpose } from '@/utils/chunkUpload'
import LibrarySelect from '@/views/gam/countManagement/arrangeDetail/flow/LibrarySelect.vue'
import { filterPictureLibraryParams, isPairPictureWorkflow } from '@/views/gam/countManagement/arrangeDetail/flow/nodeState'
import LibraryMatchResults from './LibraryMatchResults.vue'
import VlmResults from '@/components/VlmResults.vue'
import PairComparisonPanel from './PairComparisonPanel.vue'
import { normalizeApiError } from '@/utils/apiError'
import { drawTargetGeometry } from '@/utils/targetGeometry'

const { proxy } = getCurrentInstance()
const $API = proxy.$API

// State
const selectedAlgorithm = ref('')
const selectedAlgorithmInfo = ref(null)
const algorithmList = ref([])
const uploadedFiles = ref([])
const results = ref([])
const analyzing = ref(false)
const taskCreated = ref(false)
const taskId = ref(uuid())
const debugResults = ref(false)
const parameterFields = ref([])
const parameterValues = ref({})
const loadingParameters = ref(false)
const pairMode = ref(false)
const pairFiles = ref([null, null])
const pairResult = ref(null)
const pairError = ref(null)
// Legacy scenes may label library bindings as text; their keys remain stable.
const getLibraryType = field => {
  if (field?.key === 'param.faceSet' || field?.type === 'faceSet') return 'faceSet'
  if (field?.key === 'param.workClothesSet' || field?.type === 'workClothesSet') return 'workClothesSet'
  return ''
}
let stopped = false
const decisionLabel = (decision) => ({
  matched: t('imageAnalysis.matched'),
  not_matched: t('imageAnalysis.notMatched'),
  unknown: t('imageAnalysis.unknownDecision'),
  not_evaluated: t('imageAnalysis.notEvaluated')
}[decision] || t('imageAnalysis.notEvaluated'))
const previewVisible = ref(false)
const previewItem = ref(null)
const previewIndex = ref(-1)
const previewImageRef = ref(null)
const previewCanvasRef = ref(null)
const uploadRef = ref(null)
const overlayCanvasRefs = ref([])

// Computed
const analysisSteps = ['imageAnalysis.selectTask', 'imageAnalysis.uploadImage', 'imageAnalysis.startAnalysis', 'imageAnalysis.viewResults']
const analysisStage = computed(() => {
  if (analyzing.value) return 2
  if (!selectedAlgorithm.value) return 0
  if (pairMode.value) {
    if (!pairFiles.value.every(Boolean)) return 1
    return pairResult.value || pairError.value ? 3 : 2
  }
  if (uploadedFiles.value.length === 0) return 1
  const allImagesHaveResults = results.value.length === uploadedFiles.value.length &&
    uploadedFiles.value.every((_, index) => Boolean(results.value[index]))
  return allImagesHaveResults ? 3 : 2
})

const displayItems = computed(() => {
  return uploadedFiles.value.map((file, idx) => {
    const res = results.value[idx];
    return {
      name: file.name,
      // 如果后端分析返回了完整的处理后图片（包含 Mask 叠加和框），则优先展示后端图片
      preview: (res && res.fullPicture) ? res.fullPicture : file.preview,
      file: file.raw,
      analyzing: file.analyzing || false,
      result: res || null
    };
  })
})

// Init: load algorithm list
const loadAlgorithms = () => {
  const params = {
    algorithmId: '',
    algorithmCategory: '',
    algorithmUsage: '2',
    algorithmName: '',
    supplier: '',
    engineTypeList: [],
    pageNum: 1,
    pageSize: 1000
  }
  $API.algorithmInquire(params).then(res => {
    const { resData } = res
    algorithmList.value = resData?.rows || []
  }).catch(() => {
    algorithmList.value = []
  })
}
loadAlgorithms()
let firstActivation = true
onActivated(() => {
  if (firstActivation) firstActivation = false
  else loadAlgorithms()
})

// Handlers
const handleAlgorithmChange = async (val) => {
  loadingParameters.value = true
  pairMode.value = false
  pairResult.value = null
  pairError.value = null
  results.value = []
  if (taskCreated.value && selectedAlgorithmInfo.value) {
    // 切换前销毁旧的任务，释放显存
    const cancelParams = {
      mvDebug: 'Cosmo-Debug',
      taskId: taskId.value,
      algorithmCode: selectedAlgorithmInfo.value.algorithmId
    }
    await $API.pTaskCancle(cancelParams).catch(e => console.error(e))
  }
  const alg = algorithmList.value.find(a => a.algorithmId === val)
  selectedAlgorithmInfo.value = alg || null
  taskCreated.value = false
  taskId.value = uuid()
  parameterFields.value = []
  parameterValues.value = {}
  if (alg) {
    try {
      const detail = await $API.algorithmLayoutDetail({ id: alg.algorithmId })
      if (selectedAlgorithm.value !== val) return
      pairMode.value = isPairPictureWorkflow(detail?.resData?.algorithmProcessdata)
      const raw = detail?.resData?.algorithmMetadata
      const metadata = typeof raw === 'string' ? JSON.parse(raw) : raw
      parameterFields.value = filterPictureLibraryParams(metadata?.params || [], detail?.resData?.algorithmProcessdata)
        .filter(field => field.key && field.key !== 'atomicCode')
      parameterValues.value = Object.fromEntries(parameterFields.value.map(field => [field.key, String(field.defaultValue ?? '')]))
    } catch (error) { console.error('Image parameter loading failed', error) }
    finally { if (selectedAlgorithm.value === val) loadingParameters.value = false }
  }
}

const cleanupBackend = async () => {
  if (taskCreated.value && selectedAlgorithmInfo.value) {
    const cancelParams = {
      mvDebug: 'Cosmo-Debug',
      taskId: taskId.value,
      algorithmCode: selectedAlgorithmInfo.value.algorithmId
    }
    await $API.pTaskCancle(cancelParams).catch(e => console.error(e))
    taskCreated.value = false
  }
}

// 页面离开时，销毁任务释放显存
onUnmounted(async () => {
  stopped = true;
  await cleanupBackend()
  releasePreviews()
})
onDeactivated(() => { stopped = true; return cleanupBackend() })

const handleFileChange = (file) => {
  const raw = file?.raw
  const supportedTypes = new Set(['image/jpeg', 'image/png', 'image/bmp'])
  if (!raw || !supportedTypes.has(raw.type)) {
    ElMessage.error(t('basePic.photoFormatError'))
    return
  }
  if (!Number.isSafeInteger(raw.size) || raw.size <= 0) {
    ElMessage.error(t('api.error.UpLoadDataEmpty'))
    return
  }
  uploadedFiles.value.push({
    name: file.name,
    raw,
    preview: URL.createObjectURL(raw),
    analyzing: false
  })
}

const releasePreviews = () => {
  [...uploadedFiles.value, ...pairFiles.value.filter(Boolean)].forEach(file => {
    if (file.preview?.startsWith('blob:')) {
      URL.revokeObjectURL(file.preview)
    }
  })
}

const clearAll = () => {
  releasePreviews()
  uploadedFiles.value = []
  results.value = []
  pairFiles.value = [null, null]
  pairResult.value = null
  pairError.value = null
}

// 确保图片任务已创建并同步最新参数
const ensureTaskCreated = async () => {
  // 命中缓存则直接复用，避免重复走重模型加载逻辑
  if (taskCreated.value) return true
  const alg = selectedAlgorithmInfo.value
  if (!alg) return false

  try {
    const createParams = {
      mvDebug: 'Cosmo-Debug',
      taskId: taskId.value,
      algorithmCode: alg.algorithmId,
      algorithmUpdateTime: alg.algorithmUpdateTime || String(Date.now())
    }
    await $API.pTaskCreate(createParams)
    taskCreated.value = true
    return true
  } catch (err) {
    console.error('PTaskCreate failed:', err)
    ElMessage.error(t('imageAnalysis.taskCreateFailed'))

    // 🔥 如果因为模型太大导致加载超过 Axios 前端请求的超时时间，实际上后端可能还在默默拉起它。
    // 为了防止这个“脱缰”的模型永远锁死在显存里且前端丧失控制权，我们在报错捕获时发送取消令进行兜底清理。
    try {
      const cancelParams = {
        mvDebug: 'Cosmo-Debug',
      taskId: taskId.value,
        algorithmCode: alg.algorithmId
      }
      await $API.pTaskCancle(cancelParams)
    } catch(e) {}

    return false
  }
}

const handlePairFileChange = (file, index) => {
  if (analyzing.value) return
  const raw = file?.raw
  if (!raw || !['image/jpeg', 'image/png', 'image/bmp'].includes(raw.type)) {
    ElMessage.error(t('basePic.photoFormatError')); return
  }
  if (!Number.isSafeInteger(raw.size) || raw.size <= 0) {
    ElMessage.error(t('api.error.UpLoadDataEmpty')); return
  }
  if (pairFiles.value[index]?.preview) URL.revokeObjectURL(pairFiles.value[index].preview)
  pairFiles.value[index] = { name: file.name, raw, preview: URL.createObjectURL(raw) }
  pairResult.value = null
  pairError.value = null
}

const requestParameters = () => Object.entries(parameterValues.value)
  .filter(([key, value]) => value !== '' || key === 'pair.threshold' || getLibraryType(parameterFields.value.find(field => field.key === key)))
  .map(([key, value]) => ({ key, value }))

const startPairAnalysis = async () => {
  if (!pairFiles.value.every(Boolean)) { ElMessage.warning(t('imageAnalysis.pairNeedsTwo')); return }
  stopped = false
  analyzing.value = true
  pairResult.value = null
  pairError.value = null
  const uploads = []
  let side = 'A'
  try {
    if (!await ensureTaskCreated()) return
    for (let index = 0; index < 2; index++) {
      side = index ? 'B' : 'A'
      uploads.push(await uploadFileInChunks(pairFiles.value[index].raw, {
        purpose: UploadPurpose.IMAGE,
        uploadChunk: formData => $API.uploadAtomicModelTemp(formData),
        cancelUpload: data => $API.cancelAtomicModelUpload(data),
        getCapabilities: () => $API.getUploadCapabilities()
      }))
      if (stopped) return
    }
    side = 'both'
    const response = await $API.imageAnalysis({
      algorithmCode: selectedAlgorithm.value, taskId: taskId.value, requestId: uuid(),
      resultMode: debugResults.value ? 'debug' : 'business', taskConfig: { params: requestParameters() },
      uploadId: uploads[0].uploadId, referenceImage: { uploadId: uploads[1].uploadId }, needRetImg: true
    })
    if (!stopped) pairResult.value = response?.resData || {}
  } catch (error) {
    const normalized = normalizeApiError(error)
    if (!stopped) pairError.value = {
      side: normalized.payload?.resData?.errorSide || side,
      message: normalized.messageKey ? t(normalized.messageKey) : normalized.message || t('imageAnalysis.failed')
    }
  } finally {
    for (const upload of uploads) await $API.cancelAtomicModelUpload({ uploadId: upload.uploadId }).catch(() => {})
    await cleanupBackend()
    analyzing.value = false
  }
}

const startAnalysis = async () => {
  if (analyzing.value || loadingParameters.value) return
  if (pairMode.value) return startPairAnalysis()
  if (!selectedAlgorithm.value) {
    ElMessage.warning(t('imageAnalysis.selectAlgorithmFirst'))
    return
  }
  if (uploadedFiles.value.length === 0) {
    ElMessage.warning(t('imageAnalysis.uploadImageFirst'))
    return
  }

  stopped = false
  analyzing.value = true
  results.value = new Array(uploadedFiles.value.length).fill(null)

  // 1. 确保任务已创建（加载模型、初始化流水线）
  if (!await ensureTaskCreated()) {
    analyzing.value = false
    return
  }

  // 2. 逐张分析图片
  for (let i = 0; i < uploadedFiles.value.length; i++) {
    if (stopped) break
    uploadedFiles.value[i].analyzing = true
    let stagedUpload
    try {
      stagedUpload = await uploadFileInChunks(uploadedFiles.value[i].raw, {
        purpose: UploadPurpose.IMAGE,
        uploadChunk: formData => $API.uploadAtomicModelTemp(formData),
        cancelUpload: data => $API.cancelAtomicModelUpload(data),
        getCapabilities: () => $API.getUploadCapabilities()
      })
      const params = {
        algorithmCode: selectedAlgorithm.value,
        taskId: taskId.value,
        requestId: uuid(),
        resultMode: debugResults.value ? 'debug' : 'business',
        taskConfig: {
          params: requestParameters()
        },
        uploadId: stagedUpload.uploadId,
        needRetImg: true
      }
      const res = await $API.imageAnalysis(params)
      results.value[i] = res?.resData || {}
      uploadedFiles.value[i].analyzing = false

      // Draw overlay if needed
      await nextTick()
      drawOverlay(i)
    } catch (err) {
      if (stagedUpload?.uploadId) {
        await $API.cancelAtomicModelUpload({
          uploadId: stagedUpload.uploadId
        }).catch(() => {})
      }
      console.error('Analysis failed for image:', uploadedFiles.value[i].name, err)
      results.value[i] = { error: true }
      uploadedFiles.value[i].analyzing = false
    }
  }

  // 3. 所有图片分析完成后，主动销毁后端的任务，释放庞大的大模型显存！
  try {
    const cancelParams = {
      mvDebug: 'Cosmo-Debug',
      taskId: taskId.value,
      algorithmCode: selectedAlgorithmInfo.value.algorithmId
    }
    await $API.pTaskCancle(cancelParams)
    taskCreated.value = false // 标记为已销毁，下次再点开始时重新创建
  } catch (err) {
    console.warn('Backend cleanup failed:', err)
  }

  analyzing.value = false
  ElMessage.success(t('imageAnalysis.analysisComplete', { n: uploadedFiles.value.length }))
}

// Canvas overlay drawing for detection results
const drawOverlay = (index) => {
  const result = results.value[index]
  const targets = getTargets(result)
  if (!targets.length) return

  const canvasEl = document.querySelector(`canvas[data-index="${index}"]`)
  if (!canvasEl) return

  const imgEl = canvasEl.parentElement?.querySelector('img')
  if (!imgEl) return

  const imgW = imgEl.naturalWidth || imgEl.width
  const imgH = imgEl.naturalHeight || imgEl.height
  canvasEl.width = imgW
  canvasEl.height = imgH

  const ctx = canvasEl.getContext('2d')
  const colors = ['#3182ce', '#ec4899', '#f59e0b', '#10b981', '#3b82f6', '#ef4444', '#4299e1', '#06b6d4']

  targets.forEach((target, tIdx) => {
    if (!target.box || target.filtered) return
    const color = colors[tIdx % colors.length]
    // 后端返回的是像素坐标
    const { x, y, width: bw, height: bh } = target.box
    // 跳过无效的零尺寸框的矩形绘制（如 Qwen3VL 纯文本结果 box={0,0,0,0}）
    if (bw > 0 || bh > 0) {
      ctx.strokeStyle = color
      ctx.lineWidth = 2
      drawTargetGeometry(ctx, target)
    }

    const label = `${getTargetLabel(target)} ${getTargetConfidence(target)}`
    if (label) {
      let labelX = x
      let labelY = y
      if (bw === 0 && bh === 0) {
        labelX = 10
        labelY = 30 + tIdx * 25
      }
      
      ctx.font = '14px sans-serif'
      const metrics = ctx.measureText(label)
      const pad = 4
      ctx.fillStyle = color
      ctx.fillRect(labelX, labelY - 20, metrics.width + pad * 2, 20)
      ctx.fillStyle = '#ffffff'
      ctx.fillText(label, labelX + pad, labelY - 5)
    }

    // 绘制关键点 (绿色圆点)
    if (target.landmark && target.landmark.length > 0) {
      ctx.fillStyle = '#00ff00'
      target.landmark.forEach(pt => {
        ctx.beginPath()
        ctx.arc(pt.xRatio ?? pt.x, pt.yRatio ?? pt.y, 3, 0, Math.PI * 2)
        ctx.fill()
      })
    }
  })
}

// Unknown means insufficient evidence, not a negative match or an empty detector.
const decisionReason = output => output.reason === 'no_comparable_samples'
  ? t('imageAnalysis.noComparableSamples') : t('imageAnalysis.insufficientEvidence')
const emptyResultLabel = result => {
  if (result?.error) return t('imageAnalysis.failed')
  if (result?.outputs?.some(output => output.decision === 'unknown')) return t('imageAnalysis.insufficientEvidence')
  return result?.schemaVersion >= 2 ? t('imageAnalysis.noQualifyingTargets') : t('imageAnalysis.noTargetsDetected')
}

// Result helpers
const getTargets = (result) => {
  if (!result) return []
  if (Array.isArray(result.targetList)) return result.targetList
  return (result.areaList || []).flatMap(area => area.targetList || [])
}

const getTargetCount = (result) => {
  return getTargets(result).length
}

const getDisplayScore = (target) => {
  if (target?.classification) return target.classification
  if (!Array.isArray(target?.confidence)) return null
  // Older picture responses store detection first, followed by classifier scores.
  const scores = target.confidence.length > 1 ? target.confidence.slice(1) : target.confidence
  return scores.reduce((best, score) =>
    !best || (score.confidence || 0) > (best.confidence || 0) ? score : best, null)
}

const getTargetLabel = (target) => target?.texts?.length
  ? target.texts.join(' / ')
  : getDisplayScore(target)?.label || t('common.unknown')

const getTargetConfidence = (target) => {
  const score = getDisplayScore(target)?.confidence
  return score != null ? `${(score * 100).toFixed(1)}%` : '-'
}

const openPreview = (index) => {
  previewItem.value = displayItems.value[index]
  previewIndex.value = index
  previewVisible.value = true
}

// 预览大图中绘制检测框
const drawPreviewOverlay = () => {
  const result = previewItem.value?.result
  const targets = getTargets(result)
  if (!targets.length) return

  nextTick(() => {
    const canvasEl = previewCanvasRef.value
    const imgEl = previewImageRef.value
    if (!canvasEl || !imgEl) return

    const imgW = imgEl.naturalWidth || imgEl.width
    const imgH = imgEl.naturalHeight || imgEl.height
    // canvas 内部分辨率与原图一致，确保坐标对齐
    canvasEl.width = imgW
    canvasEl.height = imgH

    const ctx = canvasEl.getContext('2d')
    const colors = ['#3182ce', '#ec4899', '#f59e0b', '#10b981', '#3b82f6', '#ef4444', '#4299e1', '#06b6d4']

    targets.forEach((target, tIdx) => {
      if (!target.box || target.filtered) return
      const color = colors[tIdx % colors.length]
      const { x, y, width: bw, height: bh } = target.box
      // 跳过无效的零尺寸框的矩形绘制（如 Qwen3VL 纯文本结果 box={0,0,0,0}）
      if (bw > 0 || bh > 0) {
        ctx.strokeStyle = color
        ctx.lineWidth = Math.max(2, Math.round(imgW / 500))
        drawTargetGeometry(ctx, target)
      }

      const label = `${getTargetLabel(target)} ${getTargetConfidence(target)}`
      if (label) {
        const fontSize = Math.max(14, Math.round(imgW / 80))
        const pad = 4
        const labelH = fontSize + pad * 2
        
        let labelX = x
        let labelY = y
        if (bw === 0 && bh === 0) {
          labelX = 10
          labelY = labelH + 10 + tIdx * (labelH + 5)
        }

        ctx.font = `${fontSize}px sans-serif`
        const metrics = ctx.measureText(label)
        
        ctx.fillStyle = color
        ctx.fillRect(labelX, labelY - labelH, metrics.width + pad * 2, labelH)
        ctx.fillStyle = '#ffffff'
        ctx.fillText(label, labelX + pad, labelY - pad - 2)
      }

      // 绘制关键点 (绿色圆点)
      if (target.landmark && target.landmark.length > 0) {
        const radius = Math.max(3, Math.round(imgW / 300))
        ctx.fillStyle = '#00ff00'
        target.landmark.forEach(pt => {
          ctx.beginPath()
          ctx.arc(pt.xRatio ?? pt.x, pt.yRatio ?? pt.y, radius, 0, Math.PI * 2)
          ctx.fill()
        })
      }
    })
  })
}

const onPreviewImageLoad = () => {
  drawPreviewOverlay()
}
</script>

<style lang="scss" scoped>
.parameter-panel { margin: 0 0 16px; padding: 0 16px; background: var(--bg-white); }
.parameter-grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(240px, 1fr)); gap: 12px; }
.execution-json { max-height: 400px; overflow: auto; white-space: pre-wrap; }

.image-analysis-page {
  display: flex;
  flex-direction: column;
  height: 100%;
  padding: 0;
  min-height: 0;
  gap: 12px;
  overflow: hidden;
}

.analysis-steps {
  display: flex;
  align-items: center;
  justify-content: center;
  flex-wrap: wrap;
  gap: 10px 26px;
  flex: none;
  margin: 0;
  padding: 12px 18px;
  list-style: none;
  border: 1px solid var(--border-color);
  border-radius: 6px;
  background: var(--bg-white);
  color: var(--text-secondary);
  font-size: 13px;
}

.analysis-steps li {
  display: flex;
  align-items: center;
  gap: 10px;
  line-height: 1.5;
  &:not(:last-child)::after { content: ''; display: block; width: 54px; height: 1px; margin-left: 16px; background: var(--border-color); }
  &.is-current { color: var(--primary-color); font-weight: 600; }
  &.is-current .analysis-step-number { background: var(--primary-color); border-color: var(--primary-color); color: var(--primary-button-text, #fff); }
  &.is-past .analysis-step-number { border-color: var(--primary-color); color: var(--primary-color); }
}

.analysis-step-number { display: grid; place-items: center; width: 27px; height: 27px; flex: none; border: 1px solid var(--border-color); border-radius: 50%; font-variant-numeric: tabular-nums; font-size: 12px; }

.analysis-page-heading {
  flex-shrink: 0;
  h1 { margin: 0; font-size: 24px; line-height: 32px; font-weight: 650; letter-spacing: -0.4px; }
  p { margin: 4px 0 0; color: var(--text-secondary); font-size: 13px; }
}

/* ─ Toolbar ─ */
.toolbar-section {
  display: flex;
  align-items: center;
  justify-content: space-between;
  padding: 12px 16px;
  flex-wrap: wrap;
  gap: 8px 12px;
  background: var(--bg-white);
  border: 1px solid var(--border-color);
  border-radius: var(--radius-md, 8px);
  box-shadow: none;
  flex-shrink: 0;
}

.toolbar-left {
  display: flex;
  align-items: center;
  flex-wrap: wrap;
  gap: 8px;
  min-width: 0;
  .el-button + .el-button { margin-left: 0; }
}

.algorithm-select {
  width: 240px;
  max-width: 100%;
}

.task-select-label { color: var(--text-secondary); font-size: 13px; }
.analysis-toolbar-hint { flex-basis: 100%; margin: 0; color: var(--text-muted); font-size: 12px; line-height: 1.5; }

.toolbar-right {
  display: flex;
  align-items: center;
}

.file-count {
  font-size: 13px;
  color: var(--text-secondary);
  padding: 4px 0;
  font-variant-numeric: tabular-nums;
}

/* ─ Content ─ */
.content-section {
  flex: 1;
  min-height: 0;
  overflow-y: auto;
  padding: 14px;
  background: var(--bg-white);
  border: 1px solid var(--border-color);
  border-radius: 6px;
}

.analysis-results-heading { display: flex; align-items: center; gap: 9px; margin: 0 0 12px; font-size: 15px; line-height: 20px; font-weight: 600; }
.analysis-results-heading::before { content: ''; width: 3px; height: 16px; border-radius: 2px; background: var(--primary-color); }

.image-grid {
  display: grid;
  grid-template-columns: repeat(3, minmax(0, 1fr));
  gap: 12px;
  align-items: stretch;
}

.image-card {
  display: flex;
  flex-direction: column;
  background: var(--bg-white);
  border: 1px solid var(--border-color);
  border-radius: 6px;
  padding: 7px 7px 0;
  overflow: hidden;
  box-shadow: none;
  transition: border-color 0.15s;
  cursor: pointer;

  &:hover {
    border-color: var(--border-hover);
  }
  &:focus-visible { outline: 2px solid var(--primary-color); outline-offset: 2px; }

  &.has-result {
    border-color: var(--border-color);
  }
}

.image-wrapper {
  position: relative;
  width: 100%;
  aspect-ratio: 16 / 9;
  border-radius: 3px;
  background: var(--theme-surface-soft, #f8f9fb);
  overflow: hidden;
  flex: none;
}

.analysis-image {
  width: 100%;
  height: 100%;
  object-fit: contain;
}

.overlay-canvas {
  position: absolute;
  top: 0;
  left: 0;
  width: 100%;
  height: 100%;
  object-fit: contain;
  pointer-events: none;
}

.image-footer {
  display: flex;
  align-items: center;
  justify-content: space-between;
  gap: 8px;
  padding: 9px 3px;
}

.image-name {
  font-size: 13px;
  color: var(--text-primary);
  white-space: nowrap;
  overflow: hidden;
  text-overflow: ellipsis;
  min-width: 0;
  flex: 1;
}

.image-status {
  flex-shrink: 0;
}

.analysis-status { display: inline-flex; align-items: center; gap: 6px; color: var(--text-secondary); font-size: 12px; white-space: nowrap; }
.analysis-status::before { content: ''; width: 5px; height: 5px; border-radius: 50%; background: currentColor; }
.analysis-status.is-completed { color: var(--success-color); }
.analysis-status.is-analyzing { color: var(--warning-color); }
.analysis-status.is-failed { color: var(--danger-color); }

/* ─ Result Panel ─ */
.result-panel {
  padding: 7px 3px 10px;
  border-top: 1px solid var(--border-light);
  background: var(--bg-white);
}

.result-section {
  display: flex;
  align-items: baseline;
  gap: 8px;
  .result-label {
    font-size: 12px;
    font-weight: 600;
    color: var(--text-secondary);
    margin-bottom: 0;
    flex: none;

    &.empty-result {
      color: var(--text-tertiary, var(--text-muted));
      font-weight: 400;
      padding: 2px 0;
      margin-bottom: 0;
    }
  }
}

.result-tags {
  display: flex;
  flex-wrap: wrap;
  gap: 4px;
}

.target-tag {
  border-radius: 4px;
}

/* ─ Empty State ─ */
.empty-state {
  flex: 1;
  display: flex;
  align-items: center;
  justify-content: center;
  background: var(--bg-white);
  min-height: 220px;
  border: 1px solid var(--border-color);
  border-radius: var(--radius-md, 8px);
}

.empty-icon {
  width: 72px;
  height: 72px;
  margin: 0 auto;
  color: var(--text-muted);
}

.image-analysis-page .empty-icon svg {
  color: var(--text-muted);
  fill: none;
  stroke: var(--text-muted);

  * { fill: none; }
}

/* ─ Preview Dialog ─ */
.preview-dialog {
  :deep(.el-dialog__body) {
    padding: 16px 20px;
    max-height: 75vh;
    overflow-y: auto;
  }
}

.preview-body {
  display: flex;
  flex-direction: column;
  gap: 16px;
}

.preview-image-wrap {
  text-align: center;
  background: var(--theme-surface-soft, #f8f9fb);
  border-radius: var(--radius-sm, 4px);
  padding: 8px;
  display: flex;
  justify-content: center;
}

.preview-image-container {
  position: relative;
  display: inline-block;
  line-height: 0;
}

.preview-image {
  max-width: 100%;
  max-height: 50vh;
  object-fit: contain;
  border-radius: 4px;
}

.preview-overlay-canvas {
  position: absolute;
  top: 0;
  left: 0;
  width: 100%;
  height: 100%;
  pointer-events: none;
}

.preview-details {
  display: flex;
  flex-direction: column;
  gap: 12px;
}

.preview-targets-title {
  font-size: 14px;
  font-weight: 600;
  color: var(--text-primary);
  margin-bottom: 8px;
}

.feature-preview {
  font-family: 'Consolas', 'Monaco', 'Courier New', monospace;
  font-size: 11px;
  color: var(--text-secondary);
  word-break: break-all;
  line-height: 1.4;
}

.feature-preview-empty {
  color: var(--text-tertiary, var(--text-muted));
}

@media (max-width: 1100px) {
  .image-grid { grid-template-columns: repeat(2, minmax(0, 1fr)); }
  .analysis-steps { gap: 8px 18px; justify-content: flex-start; }
  .analysis-steps li:not(:last-child)::after { width: 24px; margin-left: 4px; }
}
@media (max-width: 760px) {
  .image-grid { grid-template-columns: minmax(0, 1fr); }
  .analysis-steps { display: grid; grid-template-columns: repeat(2, minmax(0, 1fr)); }
  .analysis-steps li:not(:last-child)::after { display: none; }
  .algorithm-select { width: min(240px, 100%); }
  .toolbar-left { width: 100%; }
}
</style>
