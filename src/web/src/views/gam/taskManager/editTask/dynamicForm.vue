<template>
  <section class="mv-content-wrap form-model" v-loading.fullscreen.lock="loading">
    <div class="demo-dynamic for-border">
      <div v-for="(item, index) in paramz" :key="index">
        <span>{{ item.group?.name || '' }}</span>
        <template v-for="(field, position) in fieldsFor(item)" :key="position">
          <el-form v-if="isVisibleField(field, position > 0)" :model="field"
            :disabled="position > 0 && !dependencyMatches(item, field)"
            label-position="right" size="small" :label-width="labelWidth || defaultLabelWidth" @submit.prevent>
            <el-form-item :prop="isTextField(field) ? 'value' : undefined" :rules="fieldRules(field)">
              <template #label>
                <span style="position:relative">
                  <span>{{ resolveParamText(field, 'name') }}</span>
                  <el-tooltip v-if="field.type !== 'visualQuestions'" style="margin-left: 6px"
                    class="item" effect="dark" placement="top" :disabled="!resolveParamText(field, 'description')">
                    <template #content><p>{{ resolveParamText(field, 'description') }}</p></template>
                    <el-icon><QuestionFilled /></el-icon>
                  </el-tooltip>
                </span>
              </template>

              <VisualQuestionEditor v-if="field.type === 'visualQuestions'" v-model="field.value" />
              <el-select v-else-if="field.type === 'select'" v-model="field.value">
                <el-option v-for="(option, idx) in field.options" :key="idx"
                  :label="resolveParamOptionLabel(option, field)" :value="option.value" />
              </el-select>
              <el-switch v-else-if="field.type === 'switch'" v-model="field.value"
                active-color="var(--theme-success, #13ce66)" active-value="1" inactive-value="0" />
              <el-checkbox-group v-else-if="field.type === 'check'" v-model="field.value" :min="position > 0 ? 1 : undefined">
                <el-checkbox v-for="(option, idx) in field.options" :key="idx" :value="option.value">
                  {{ resolveParamOptionLabel(option, field) }}
                </el-checkbox>
              </el-checkbox-group>
              <el-radio-group v-else-if="field.type === 'radio'" v-model="field.value">
                <el-radio v-for="(option, idx) in field.options" :key="idx" :value="option.value">
                  {{ resolveParamOptionLabel(option, field) }}
                </el-radio>
              </el-radio-group>
              <el-slider v-else-if="field.type === 'slider'" v-model="field.value" style="width:210px"
                :min="Number(field.range.split(',')[0])" :max="Number(field.range.split(',')[1])" />
              <el-input v-else-if="field.type === 'textarea'" v-model.trim="field.value" style="width:210px"
                type="textarea" :autosize="{ minRows: 2, maxRows: 4 }" maxlength="500" />
              <template v-else-if="field.type === 'initialPoint'">
                <el-input v-model.trim="field.value" type="text" :placeholder="confidencePlaceholder(field)" style="width:120px" />
                <el-input v-model.trim="field.correlation.value" type="text" style="margin-left:20px;width:120px" />
              </template>
              <el-input v-else-if="isTextField(field)" v-model.trim="field.value" type="text"
                :placeholder="confidencePlaceholder(field)" />
              <div v-else-if="field.type === 'confidenceConfig'" class="confidence-div">
                <el-select v-model="field.confidenceConfigValue1" class="confidence-select">
                  <el-option v-for="option in confidenceList" :key="option.value" :label="option.label" :value="option.value" />
                </el-select>
                <div class="confidence-span">{{ t('action.fineTune') }}</div>
                <el-slider v-model="field.confidenceConfigValue2" class="confidence-slider" :marks="marks"
                  show-input :min="-100" :max="100" />
              </div>
              <div v-else-if="field.type === 'distanceRate'" class="confidence-div">
                <el-input v-model.trim="field.value" type="text" :placeholder="confidencePlaceholder(field)" />
                <el-button @click="openDistanceDialog(field)" type="primary" size="small" class="ui-secondary-button">
                  {{ t('action.measureDistance') }}
                </el-button>
              </div>
              <el-select v-else-if="field.type === 'commoditySet' || field.type === 'workClothesSet'"
                v-model="field.value" filterable>
                <el-option v-for="option in networkOptions" :key="option.value" :label="option.label" :value="option.value" />
              </el-select>
              <el-transfer v-else-if="field.type === 'faceSet'" v-model="transferList" :data="transferData"
                style="text-align: left;margin-bottom:20px" filterable target-order="push"
                :titles="[t('common.unselected'), t('common.selected')]"
                :button-texts="[t('action.moveLeft'), t('action.moveRight')]"
                :format="{ noChecked: '${total}', hasChecked: '${checked}/${total}' }" />
            </el-form-item>
          </el-form>
        </template>
      </div>
    </div>
    <distance-dialog v-model:visible="distanceDialogVisible" :channelId="channelId" @confirm="handleDistanceConfirm" />
  </section>
</template>

<script setup>
import VisualQuestionEditor from '@/components/VisualQuestionEditor.vue'
import { validCatalog } from '@/utils/visualQuestions'
import { ref, watch, computed, toRaw, onBeforeUnmount, getCurrentInstance } from 'vue'
import { t, currentLocale } from '@/i18n'
import {
  resolveResourceParamText,
  resolveResourceParamOptionLabel
} from '@/utils/i18nResource'
import { QuestionFilled } from '@element-plus/icons-vue'
import DistanceDialog from './distanceDialog.vue'
import {
  filterChannelEditableParams,
  filterTaskParamsForSubmission,
  flattenTaskParamTree,
  getParamDependencyCycleBreakIndexes,
  getParamDependencyKey,
  serializeTaskParamTree
} from '@/utils/taskParamOwnership'

const { proxy } = getCurrentInstance()

const props = defineProps({
  algorithmCode: [String, Number],
  alarmType: String,
  labelWidth: String,
  channelId: String,
  isHigher: Boolean,
  modelValue: {
    type: Array,
    default: () => []
  }
})

const emit = defineEmits(['update:modelValue'])

const defaultLabelWidth = computed(() =>
  currentLocale.value === 'en-US' ? '350px' : '250px'
)

const resolveParamText = (item, field) =>
  resolveResourceParamText(item, props.algorithmCode, field)

const resolveParamOptionLabel = (option, parentItem) =>
  resolveResourceParamOptionLabel(option, parentItem, props.algorithmCode)

const loading = ref(false)
const paramz = ref([])
const switchValue = computed(() => flattenTaskParamTree(paramz.value).some(
  (param) => param.key === 'isEnabled' && String(param.value) === '1'
) ? '1' : '0')
const transferList = ref([])
const transferData = ref([])
const confidencePlaceholder = (item) => {
  const value = item.modelConfidenceHigh
  if (value == null || !Number.isFinite(Number(value)) || value < 0 || value > 1) return ''
  return `${t('glossary.defaultValue')}: ${Number(Number(value).toFixed(3))}`
}

const confidenceList = computed(() => [
  { label: t('glossary.strictThreshold'), value: 0 },
  { label: t('glossary.recommendedThreshold'), value: 1 }
])
const marks = computed(() => ({
  '-100': t('glossary.sensitive'),
  '100': t('glossary.strict')
}))
const networkOptions = ref([])
const distanceParamTarget = ref(null)
const distanceDialogVisible = ref(false)

const showForm = senior => props.isHigher || (senior != 1 && senior != 2)
const fieldsFor = item => {
  if (!showForm(item.senior)) return []
  return item.type === 'switch' || item.type === 'select' ? [item, ...item.children] : [item]
}

const isTextField = field => ['text', 'number', 'initialPoint'].includes(field.type)
const columnTypes = new Set([
  'select', 'switch', 'check', 'radio', 'slider', 'textarea', 'text', 'number', 'visualQuestions',
  'confidenceConfig', 'distanceRate', 'commoditySet', 'workClothesSet', 'faceSet'
])

function isVisibleField(field, child) {
  if (!showForm(field.senior)) return false
  if (child) {
    // These dependent controls can omit isColumn in existing task metadata.
    if (['switch', 'text', 'visualQuestions'].includes(field.type)) return true
    if (field.type === 'number') return false
  } else {
    if (field.type === 'initialPoint') return true
    if (isTextField(field) && field.key === 'LeadsRadio' && switchValue.value !== '1') return false
  }
  return field.isColumn == true && columnTypes.has(field.type)
}

const dependencyMatches = (parent, child) => {
  // Preserve the legacy form's loose matching for numeric/string switch values.
  // eslint-disable-next-line eqeqeq
  return child?.dependsOn?.value == parent?.value
}

let hydrationVersion = 0
let hydrating = false
let lastEmittedModel = null

const loadLibraryOptions = (version) => {
  const currentParams = paramz.value.flatMap((param) => [param, ...(param.children || [])])
  currentParams.forEach((item) => {
    if (item.type === 'commoditySet' || item.type === 'workClothesSet') {
      const isThings = item.type === 'commoditySet'
      const query = isThings ? proxy.$API.queryThingsLibInfo : proxy.$API.queryPersonLibInfo
      query({ pageNum: 1, pageSize: 1000 }).then(({ resData }) => {
        if (version !== hydrationVersion) return
        const libraries = isThings ? resData?.thingsLibList : resData?.personLibList
        networkOptions.value = (libraries || []).map((obj) => ({ label: obj.name, value: obj.id }))
        if (!item.value) item.value = networkOptions.value[0]?.value
      })
    } else if (item.type === 'faceSet') {
      proxy.$API.queryFaceLibInfo({ pageNum: 1, pageSize: 1000 }).then(({ resData }) => {
        if (version !== hydrationVersion) return
        transferData.value = (resData?.faceLibList || []).map((obj) => ({ key: String(obj.id), label: obj.name }))
      })
    }
  })
}

const switchMethods = (data) => {
  let arr = []
  const editableKeys = new Set(data.map((item) => String(item.key)))
  const cycleBreakIndexes = getParamDependencyCycleBreakIndexes(data)
  data.forEach((item, itemIndex) => {
    if (item.type == 'slider') {
      item.value = Number(item.value)
    }
    item.children = []
    data.forEach((el, childIndex) => {
      if (
        item.key == getParamDependencyKey(el) &&
        !cycleBreakIndexes.has(childIndex)
      ) {
        item.children.push(el)
      }
    })
    const dependencyKey = getParamDependencyKey(item)
    if (
      dependencyKey === undefined ||
      cycleBreakIndexes.has(itemIndex) ||
      !editableKeys.has(dependencyKey)
    ) {
      arr.push(item)
    }
  })

  paramz.value = arr
}

const parseRegExpr = (rule) => {
  const r = (rule || '').toString().trim()
  if (!r) return /.*/
  if (r.startsWith('/') && r.lastIndexOf('/') > 0) {
    const last = r.lastIndexOf('/')
    const pattern = r.slice(1, last)
    const flags = r.slice(last + 1)
    try {
      return new RegExp(pattern, flags)
    } catch {
      return /.*/
    }
  }
  try {
    return new RegExp(r)
  } catch {
    return /.*/
  }
}
const fieldRules = field => isTextField(field) ? [{
  pattern: parseRegExpr(field.regexpr),
  message: resolveParamText(field, 'failedTip') || resolveParamText(field, 'description'),
  trigger: ['blur', 'change']
}] : undefined

const buildParamPayload = (source = paramz.value) =>
  serializeTaskParamTree(source, { faceSetIds: transferList.value })

const emitParamUpdates = () => {
  const payload = buildParamPayload()
  lastEmittedModel = payload
  emit('update:modelValue', payload)
  return payload
}

const dependsOn = (newVal) => {
  const data = filterChannelEditableParams(
    JSON.parse(JSON.stringify(newVal || []))
  )
  for (var i = 0; i < data.length - 1; i++) {
    for (var j = i + 1; j < data.length; j++) {
      if (JSON.stringify(data[i].group) == JSON.stringify(data[j].group)) {
        delete data[j].group
      }
    }
  }
  let arr = []
  let initialPoint = {}
  let endPoint = {}
  data.forEach((item) => {
    if (item.type === 'confidenceConfig') {
      item.value = item.value ?? item.defaultValue ?? '0,0'
      const confidenceValues = String(item.value).split(',')
      const confidenceValue1 = Number(confidenceValues[0])
      const confidenceValue2 = Number(confidenceValues[1])
      item.confidenceConfigValue1 = Number.isFinite(confidenceValue1)
        ? confidenceValue1
        : 0
      item.confidenceConfigValue2 = Number.isFinite(confidenceValue2)
        ? confidenceValue2
        : 0
    }
    if (item.type == 'initialPoint') {
      initialPoint = item
    } else if (item.type == 'endPoint') {
      endPoint = item
    } else {
      // 确保所有字段都有值，优先使用 value，其次使用 defaultValue
      if (item.value === null || item.value === undefined) {
        item.value = item.defaultValue ?? ''
      }
      arr.push(item)
    }
  })
  if (initialPoint.key) {
    initialPoint.correlation = endPoint
    arr.push(initialPoint)
  }

  switchMethods(arr)
}

const collect = () => buildParamPayload()

const validateAndCollect = async () => {
  const params = collect()
  return { valid: validInput(params), params }
}

const validInput = (obj) => {
  console.log('validInput 接收到的数据:', JSON.parse(JSON.stringify(obj)))

  if (obj && obj.length) {
    const arr = filterTaskParamsForSubmission(filterChannelEditableParams(obj))

    console.log('过滤后的验证数据:', JSON.parse(JSON.stringify(arr)))

    for (let i = 0; i < arr.length; i++) {
      const param = arr[i]
      if (param.type === 'visualQuestions' && !validCatalog(param.value)) {
        proxy.$message.error(t('visualQuestions.invalid'))
        return false
      }
      console.log(`验证字段 ${param.name}:`, param.value, '类型:', param.type)

      // 检查必填字段
      if (param.regexpr) {
        // 确保值不为空
        const valueToCheck = (param.value !== null && param.value !== undefined) ? param.value.toString() : ''

        let reg = parseRegExpr(param.regexpr)
        try {
          if (!reg.test(valueToCheck)) {
            console.error(`${param.name} 验证失败:`, valueToCheck, '正则:', param.regexpr)
            proxy.$message.error(t('validate.fieldInvalid', { field: param.name }))
            return false
          }
        } catch (e) {
          console.error('正则有误==>', e)
          proxy.$message.error(t('validate.regexInvalid', { field: param.name }))
          return false
        }
      }

    }
  }
  return true
}

const openDistanceDialog = (param) => {
  distanceParamTarget.value = param
  distanceDialogVisible.value = true
}

const handleDistanceConfirm = (val) => {
  if (distanceParamTarget.value) distanceParamTarget.value.value = val
  distanceParamTarget.value = null
}

// A parent echo is the same emitted array. External replacements and in-place
// resets rebuild the draft; no timer or second model contract participates.
watch(
  [() => props.modelValue, () => props.algorithmCode, () => props.channelId],
  ([model, algorithmCode, channelId], previous = []) => {
    if (toRaw(model) === lastEmittedModel &&
        algorithmCode === previous[1] && channelId === previous[2]) {
      lastEmittedModel = null
      return
    }
    lastEmittedModel = null
    const version = ++hydrationVersion
    hydrating = true
    dependsOn(model)
    const faceParam = flattenTaskParamTree(paramz.value).find((param) => param.type === 'faceSet')
    transferList.value = String(faceParam?.value || '').split(',').filter(Boolean)
    transferData.value = []
    networkOptions.value = []
    distanceDialogVisible.value = false
    distanceParamTarget.value = null
    hydrating = false
    loadLibraryOptions(version)
  },
  { immediate: true, deep: true }
)

watch([paramz, transferList], () => {
  if (!hydrating) emitParamUpdates()
}, { deep: true, flush: 'sync' })

onBeforeUnmount(() => { hydrationVersion += 1 })

defineExpose({ validateAndCollect, collect })
</script>

<style lang="scss" scoped>
.model-tit {
  font-size: 16px;
  line-height: 16px;
  color: var(--theme-text, #000);
  font-weight: normal;
  margin: 5px 0;
}

.for-border {
  border-radius: 10px;
}

.right-desc {
  position: absolute;
  left: 103%;
  top: 0;
}

.tips {
  margin-right: 5px;
}

.slider {
  width: min(500px, 100%);
}

.btn-wrap {
  display: flex;
  justify-content: center;

  .el-button+.el-button {
    margin-left: 20px;
  }
}

.form-model {
  min-width: 0;
  max-width: 100%;

  :deep(.el-form-item__content) {
    min-width: 0;
  }

  :deep(.el-input__inner) {
    width: 100%;
    min-width: 0;
  }
}

.form-model :deep(.el-form-item__label) {
  text-align: right !important;
}

:deep(.el-input) {
  width: 210px;
  max-width: 100%;
}

:deep(.el-select) {
  width: 230px;
  max-width: 100%;
}

button {
  padding: 8px 18px;
}

.confidence-div {
  display: flex;
  flex-wrap: wrap;
  align-items: center;
  gap: 12px;
  width: 100%;
  min-width: 0;
}

.confidence-select {
  width: 230px;
  max-width: 100%;
  flex: 0 1 230px;
}

.confidence-span {
  margin: 0;
  flex-shrink: 0;
  font-size: 14px;
  color: var(--el-text-color-regular);
  white-space: nowrap;
}

.confidence-slider {
  flex: 1 1 280px;
  width: 100%;
  min-width: 0;
  display: flex;
  align-items: center;

  :deep(.el-slider__runway) {
    flex: 1 1 0;
    width: auto;
    min-width: 64px;
    margin-left: 8px;
    margin-right: 16px;
    margin-bottom: 24px;
  }

  :deep(.el-slider__input) {
    flex: 0 0 120px;
    width: 120px;
    margin-left: 0;
  }

  :deep(.el-input) {
    width: 100%;
    min-width: 0;
  }

  :deep(.el-input__inner) {
    width: 100%;
    min-width: 0;
    text-align: center;
  }

  :deep(.el-slider__marks-text) {
    font-size: 12px;
    color: var(--text-secondary);
  }

  :deep(.el-slider__marks-text:last-child) {
    width: 30px;
  }
}
</style>

<style>
.my-slider .el-form-item__content {
  width: auto;
  min-width: 0;
  max-width: 100%;
}

.form-model .el-form-item__label {
  text-align: right !important;
}

/* 确保所有表单项的label都右对齐 */
.demo-dynamic .el-form-item__label {
  text-align: right !important;
  justify-content: flex-end !important;
}

/* 修复可能的flex布局问题 */
.demo-dynamic .el-form-item .el-form-item__label {
  display: flex !important;
  align-items: center !important;
  justify-content: flex-end !important;
}
</style>
