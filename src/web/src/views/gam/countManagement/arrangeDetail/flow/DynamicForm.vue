<template>
  <div class="form-body">
    <el-form label-position="left">
      <div v-if="isAreaAlarmAction" class="area-rule-overview">
        <div class="area-rule-overview__title">{{ t('flow.areaRule.title') }}</div>
        <el-form-item :label="t('flow.areaRule.purposeLabel')" class="form-flex">
          <el-select
            v-model="areaRulePurpose"
            class="form-content"
            size="small"
            :disabled="areaRuleUiType === AREA_RULE_UI_TYPES.UNKNOWN"
            @change="handleAreaRulePurposeChange"
          >
            <el-option :label="t('flow.areaRule.purposes.alarm')" value="alarm" />
            <el-option :label="t('flow.areaRule.purposes.statistics')" value="statistics" />
            <el-option
              v-if="areaRulePurpose === 'compatibility'"
              :label="t('flow.areaRule.purposes.compatibility')"
              value="compatibility"
            />
          </el-select>
        </el-form-item>
        <el-form-item :label="t('flow.areaRule.typeLabel')" class="form-flex">
          <el-select
            v-model="areaRuleUiType"
            class="form-content"
            size="small"
            :disabled="areaRuleUiType === AREA_RULE_UI_TYPES.UNKNOWN"
            @change="handleAreaRuleTypeChange"
          >
            <el-option
              v-for="option in areaRuleTypeOptions"
              :key="option.value"
              :label="option.label"
              :value="option.value"
            />
          </el-select>
        </el-form-item>
        <div class="area-rule-summary" :class="{ 'is-warning': areaRuleUiType === AREA_RULE_UI_TYPES.UNKNOWN }">
          <div class="area-rule-summary__label">{{ t('flow.areaRule.summaryLabel') }}</div>
          <div>{{ areaRuleSummary }}</div>
          <div v-if="areaRuleUiType !== AREA_RULE_UI_TYPES.AREA_COUNT && areaRuleUiType !== AREA_RULE_UI_TYPES.PASS_FLOW && areaRuleUiType !== AREA_RULE_UI_TYPES.UNKNOWN" class="area-rule-summary__note">
            {{ t('flow.areaRule.downstreamNote') }}
          </div>
          <div v-if="areaRuleUiType === AREA_RULE_UI_TYPES.LEGACY_TARGET_LIMIT" class="area-rule-summary__note">
            {{ t('flow.areaRule.legacyNote') }}
          </div>
        </div>
      </div>
      <div v-for="(item, index) in paramConfigs" :key="index">
        <el-form-item v-if="!specialTypes.includes(item.type) && showFormItem(item)" class="form-flex" :prop="item.key">
          <template #label>
            <span style="display:inline-block;">
              {{ resolveParamText(item, 'name') }}
              <el-tooltip effect="dark" :content="resolveParamText(item, 'description')" placement="top">
                <el-icon class="help-icon">
                  <QuestionFilled />
                </el-icon>
              </el-tooltip>
            </span>
          </template>

          <!-- 下拉选择框 -->
          <library-select
            v-if="isPictureMatchLibrary(item)"
            v-model="item.value"
            @update:model-value="updatePictureMatchParam(item, $event)"
            :type="item.key === 'param.faceSet' ? 'faceSet' : 'workClothesSet'"
            class="form-content"
          />
          <div v-else-if="item.type.includes('modelSelect')">
            <el-select v-model="item.value" class="form-content" @change="modelSelectChange" :placeholder="t('validate.pleaseSelect', { name: '' })" filterable :filter-method="filterModelOptions" @visible-change="handleModelSelectVisibility" size="small">
              <el-option v-for="obj in filteredModelOptions" :key="obj.model.atomicCode" :label="obj.label" :value="obj.model.atomicCode" :title="obj.reason || obj.display.description" :disabled="obj.disabled" class="model-select-option">
                <span class="model-option-title">{{ obj.label }}</span>
                <span v-if="obj.reason || obj.display.subtitle" class="model-option-subtitle">{{ obj.reason || obj.display.subtitle }}</span>
              </el-option>
            </el-select>
            <div v-if="isDetectorNode && (inferenceSizeOptions.length || inferenceInputSize)" class="inference-input-size">
              <label :for="inferenceSizeId">{{ t('glossary.inferenceInputSize') }}</label>
              <el-select :id="inferenceSizeId" v-model="inferenceInputSize" class="form-content" size="small" :aria-label="t('glossary.inferenceInputSize')">
                <el-option v-for="option in inferenceSizeOptions" :key="option.value" :value="option.value" :label="option.label + (option.isDefault ? ` (${t('glossary.defaultInputSize')})` : '')" />
              </el-select>
              <div>{{ t('glossary.inputSizeNextStart') }}</div>
              <div v-if="!inferenceSizeValid" role="alert">{{ t('glossary.invalidInputSize') }}</div>
            </div>
            <div v-if="item.type === 'modelSelect_detector' && graphCandidateStatus !== 'ready'" class="model-option-subtitle">{{ t(graphCandidateStatus === 'pending' ? 'validate.graphModelChecking' : 'validate.graphModelUnavailable') }}</div>
          </div>

          <div v-else-if="item.type === 'trackSelect'">
            <el-select v-model="item.value" class="form-content" @change="trackSelectChange" :placeholder="t('validate.pleaseSelect', { name: '' })" filterable :filter-method="filterTrackOptions" @visible-change="handleModelSelectVisibility($event, true)" size="small">
              <el-option v-for="obj in filteredTrackOptions" :key="obj.value" :label="obj.label" :value="obj.value" :title="obj.display.description" class="model-select-option">
                <span class="model-option-title">{{ obj.label }}</span>
                <span v-if="obj.display.subtitle" class="model-option-subtitle">{{ obj.display.subtitle }}</span>
              </el-option>
            </el-select>
          </div>

          <div v-else-if="item.type === 'select'">
            <el-select v-model="item.value" class="form-content" :placeholder="t('validate.pleaseSelect', { name: '' })" filterable size="small">
              <el-option v-for="obj in item.options" :key="obj.value" :label="resolveParamOptionLabel(item, obj)" :value="obj.value">
              </el-option>
            </el-select>
          </div>

          <!-- 单选框 -->
          <div v-else-if="item.type === 'radio'">
            <el-radio-group v-model="item.value" size="small">
              <el-radio v-for="obj in item.options" :key="obj.value" :value="obj.value">{{ resolveParamOptionLabel(item, obj) }}</el-radio>
            </el-radio-group>
          </div>

          <!-- 开关 -->
          <div v-else-if="item.type=== 'switch'">
            <el-switch v-model="item.value" active-value="1" inactive-value="0"></el-switch>
          </div>

          <VisualQuestionEditor v-else-if="item.type === 'visualQuestions'" v-model="item.value" />

          <!-- 输入框 -->
          <div v-else-if="item.type=== 'text'">
            <el-input v-model="item.value" class="form-content" size="small" @update:model-value="updatePictureMatchParam(item, $event)"></el-input>
          </div>

          <!-- 树选择器多选 -->
          <div v-else-if="item.type === 'labelsSelect'">
            <tree-select-multiple v-model="item.value" :data="displayTreeSelectData" :multiple="true"></tree-select-multiple>
          </div>

        </el-form-item>

        <!-- labelFilterList 标签过滤定制组件 -->
        <el-form-item v-else-if="(item.type === 'labelFilterList' || item.type === 'labelAdjust') && showFormItem(item)" :prop="item.key" label-width="90px">
          <template #label>
            <span style="display:inline-block;">
              {{ resolveI18nText(item, 'name') }}
              <el-tooltip effect="dark" :content="resolveI18nText(item, 'description')" placement="top">
                <el-icon class="help-icon">
                  <QuestionFilled />
                </el-icon>
              </el-tooltip>
            </span>
          </template>

          <div class="collapse-body">
            <div v-for="(subItem, index) in targetLabelArr" :key="index">
              <div class="collapse-top">
                <el-icon class="collapse-arrow" @click="toggleCollapse(subItem)">
                  <ArrowDown v-if="subItem.collapse" />
                  <ArrowRight v-else />
                </el-icon>
                <span class="target-label">{{ t('glossary.targetLabel') }}</span>
                <el-select v-model="subItem.labelCode" class="collapse-select" size="small" @change="collapseSelectChange(subItem)">
                  <div v-for="obj in labelFilterList" :key="obj.atomicCode">
                    <div class="group-span">{{ modelDisplayLabel(obj) }}</div>
                    <div>
                      <el-option v-for="subObj in obj.labelList" :key="subObj.label" :label="`${subObj.nameCN}（${subObj.class_name}）`" :value="subObj.class_name">
                      </el-option>
                    </div>
                  </div>
                </el-select>
                <el-icon class="plus-icon" @click="addTargetLabel">
                  <CirclePlus />
                </el-icon>
                <el-icon class="close-icon" @click="deleteTargetLabel(index)">
                  <CircleClose />
                </el-icon>
              </div>
              <div class="collapse-content" v-show="subItem.collapse">
                <div v-if="item.type === 'labelFilterList'">
                  <span>{{ t('glossary.minSizeEnabled') }}{{ localeColon }}</span>
                  <el-switch v-model="subItem.sideMinIsEnable" active-value="1" inactive-value="0"></el-switch>
                </div>
                <div v-else-if="item.type === 'labelAdjust'">
                  <span>{{ t('glossary.confidenceAdjust') }}{{ localeColon }}</span>
                  <el-radio-group v-model="subItem.confidenceValue">
                    <el-radio value="1">{{ t('glossary.positiveAdjust') }}</el-radio>
                    <el-radio value="0">{{ t('glossary.noAdjust') }}</el-radio>
                    <el-radio value="-1">{{ t('glossary.negativeAdjust') }}</el-radio>
                  </el-radio-group>
                </div>
              </div>
            </div>
          </div>
        </el-form-item>

        <!-- labelList 标签过滤定制组件 -->
        <el-form-item v-else-if="item.type === 'labelList' && showFormItem(item)" :prop="item.key">
          <template #label>
            <span style="display:inline-block;">
              {{ resolveI18nText(item, 'name') }}
              <el-tooltip effect="dark" :content="resolveI18nText(item, 'description')" placement="top">
                <el-icon class="help-icon">
                  <QuestionFilled />
                </el-icon>
              </el-tooltip>
            </span>
          </template>

          <el-select v-model="item.value" class="form-content" size="small">
            <div v-for="obj in labelFilterList" :key="obj.atomicCode">
              <div class="group-span">{{ modelDisplayLabel(obj) }}</div>
              <div>
                <el-option v-for="subObj in obj.labelList" :key="subObj.label" :label="`${subObj.nameCN}（${subObj.class_name}）`" :value="subObj.class_name">
                </el-option>
              </div>
            </div>
          </el-select>
        </el-form-item>

        <!--  labelTargetLimit 标签目标数量定制组件-->
        <el-form-item v-else-if="item.type === 'labelTargetLimit' && showFormItem(item)" :prop="item.key" label-width="90px">
          <template #label>
            <span style="display:inline-block;">
              {{ resolveI18nText(item, 'name') }}
              <el-tooltip effect="dark" :content="resolveI18nText(item, 'description')" placement="top">
                <el-icon class="help-icon">
                  <QuestionFilled />
                </el-icon>
              </el-tooltip>
            </span>
          </template>

          <div class="collapse-body">
            <div v-for="(item, index) in targetLimitLabelArr" :key="index">
              <div class="collapse-top">
                <el-icon class="collapse-arrow" @click="toggleCollapse(item)">
                  <ArrowDown v-if="item.collapse" />
                  <ArrowRight v-else />
                </el-icon>
                <span class="target-label">{{ t('glossary.targetLabel') }}</span>
                <el-select v-model="item.labelCode" class="collapse-select" size="small" @change="collapseSelectChange(item, 'labelTargetLimit')">
                  <div v-for="obj in atomicList" :key="obj.atomicCode">
                    <div class="group-span">{{ modelDisplayLabel(obj) }}</div>
                    <div>
                      <el-option v-for="subObj in obj.labelList" :key="subObj.label" :label="`${subObj.nameCN}（${subObj.class_name}）`" :value="subObj.class_name">
                      </el-option>
                    </div>
                  </div>
                </el-select>
                <el-icon class="plus-icon" @click="addTargetLabel('labelTargetLimit')">
                  <CirclePlus />
                </el-icon>
                <el-icon class="close-icon" @click="deleteTargetLabel(index,'labelTargetLimit')">
                  <CircleClose />
                </el-icon>
              </div>
              <div class="collapse-content" v-show="item.collapse">
                <span>{{ t('glossary.alertCondition') }}{{ localeColon }}</span>
                <el-select v-model="item.targetCondition" style="width:130px;" size="small">
                  <el-option v-for="obj in warnConditions" :key="obj.value" :label="resolveI18nOptionLabel(obj)" :value="obj.value"></el-option>
                </el-select>
                <span style="margin-left:10px;">{{ t('glossary.targetCount') }}{{ localeColon }}</span>
                <el-input v-model="item.targetNum" style="width:130px;" size="small" type="number"></el-input>
              </div>
            </div>
          </div>
        </el-form-item>

        <el-form-item
          v-if="isVideoCategoryFilter && item.type === 'labelFilterList' && showFormItem(item) && (availableBehaviorFilters.length || selectedBehaviorFilters.length)"
          :label="t('glossary.behaviorAttributes')"
          label-width="90px"
        >
          <el-select
            v-model="selectedBehaviorFilters"
            class="form-content"
            size="small"
            multiple
            clearable
            :placeholder="t('validate.pleaseSelect', { name: '' })"
          >
            <el-option
              v-for="behavior in availableBehaviorFilters"
              :key="behavior.class_name"
              :label="`${behavior.nameCN}（${behavior.class_name}）`"
              :value="behavior.class_name"
            />
          </el-select>
        </el-form-item>

        <!-- modelSelect 定制化组件  -->
        <div class="select-table-body" v-if="item.type.includes('modelSelect') && !['modelSelect_dino','modelSelect_ocr','modelSelect_sam2','modelSelect_qwen3vl','modelSelect_qwen3_5'].includes(item.type)">
          <div class="select-table-title">{{ t('glossary.selectLabel') }}</div>
          <el-table :data="labelList" class="model-label-table" border size="small">
            <el-table-column type="index" :label="t('field.no')" align="center" width="44">
            </el-table-column>
            <el-table-column prop="nameCN" :label="t('field.name')" min-width="150" class-name="model-label-name" show-overflow-tooltip>
            </el-table-column>
            <el-table-column prop="class_name" :label="t('glossary.classId')" min-width="150" class-name="model-label-name" show-overflow-tooltip>
            </el-table-column>
            <el-table-column prop="used" :label="t('glossary.isUsed')" align="center" width="66">
              <template #default="scope">
                <el-checkbox v-model="scope.row.used"></el-checkbox>
              </template>
            </el-table-column>
          </el-table>
        </div>

        <div v-if="item.type === 'taskList'" class="select-table-body">
          <div class="select-table-title">{{ t('glossary.selectAlgorithm') }}</div>
          <tree-transfer ref="transferRef" v-model:fromData="fromData" v-model:toData="toData" :titleList="[t('glossary.unselectedAlg'), t('glossary.selectedAlg')]" :defaultProps="{
              id: 'id',
              parentId: 'parentId',
              label: 'label',
              children: 'children',
              disabled: 'disabled'
            }" rootPid="0" @add="handleAdd" @remove="handleremove">
            <template #from-title>{{ t('glossary.unselectedAlg') }} {{ countLeafNodes(fromData) }}</template>
            <template #to-title>{{ t('glossary.selectedAlg') }} {{ countLeafNodes(toData) }}</template>
          </tree-transfer>
        </div>

        <!-- 条件判断定制组件  -->
        <div v-else-if="item.type === 'condition'">
          <condition-view ref="conditionRef" :condition="condition" :flowData="conditionFlowData" :atomicList="atomicList" @onClick="onClick"></condition-view>
        </div>
      </div>
    </el-form>
  </div>
</template>

<script setup>
import { graphModelOptions, allowedAdditionalModels, createLatestRequest } from './graphModelPolicy.js'
import VisualQuestionEditor from '@/components/VisualQuestionEditor.vue'
import { matchesParamDependency } from '@/utils/taskParamOwnership'
import { ref, onMounted, onBeforeUnmount, getCurrentInstance, watch, computed, toRef, inject } from 'vue'
import ConditionView from './ConditionView.vue'
import LibrarySelect from './LibrarySelect.vue'
import { v4 } from 'uuid'
import { flowEditorKey } from './flowEditorContext.js'
import TreeSelectMultiple from './TreeSelectMultiple.vue'
import TreeTransfer from 'tree-transfer-vue3'
import _ from 'lodash'
import {
  QuestionFilled,
  ArrowDown,
  ArrowRight,
  CirclePlus,
  CircleClose
} from '@element-plus/icons-vue'
import { t, localeColon, currentLocale } from '@/i18n'
import { resolveI18nText, resolveI18nOptionLabel } from '@/utils/i18nResource'
import { resolvePresetModelDisplay } from '@/utils/presetModelDisplay'
import { loadModelDisplaySources, withModelDisplaySource } from '@/utils/modelDisplaySources'
import { inputSizeOptions, defaultInputSizeValue, isInputSizeValid } from '@/utils/inferenceInputSize'
import {
  AREA_RULE_UI_TYPES,
  applyAreaRuleUiType,
  buildAreaRuleSummary,
  getAreaRuleFieldText,
  getAreaRuleOptionLabel,
  getAreaRulePurpose,
  inferAreaRuleUiType,
  mergeParamsPreservingUnknown,
  separateInactiveAreaRuleFields
} from './areaRuleCompatibility.js'
import {
  collectAlarmAlgorithms,
  isAlarmAlgorithmsKey
} from './linkageFormCompatibility.js'
import { behaviorFilterOptions, buildBehaviorFilterParams, readBehaviorFilters } from './behaviorFilter.js'

// Props
const props = defineProps({
  graphContext: { type: Object, default: () => ({}) },
  flowData: {
    type: Object,
    default: () => ({})
  },
  actionDetail: {
    type: Object,
    required: true
  },
  configObject: {
    type: Object,
    default: () => ({})
  },
  sceneParams: {
    type: Array,
    default: () => []
  },
  atomicList: {
    type: Array,
    default: () => []
  }
})
const emit = defineEmits(['config-change', 'picture-match-param-change'])

const isPictureLibraryMatch = computed(
  () => (props.actionDetail?.actionId || props.actionDetail?.id) === 'PB_00006'
)
const isPicturePairMatch = computed(() => (props.actionDetail?.actionId || props.actionDetail?.id) === 'PB_00007')
const isPictureComparison = computed(() => isPictureLibraryMatch.value || isPicturePairMatch.value)
const isVideoCategoryFilter = computed(() => (props.actionDetail?.actionId || props.actionDetail?.id) === 'BA_00002')
const isPairThreshold = item => isPicturePairMatch.value && item.key === 'pair.threshold'
const isPictureMatchLibrary = item => isPictureLibraryMatch.value &&
  (item.key === 'param.faceSet' || item.key === 'param.workClothesSet')
const updatePictureMatchParam = (item, value) => {
  if (!isPairThreshold(item) && !isPictureMatchLibrary(item) && !(isPictureLibraryMatch.value && item.key === 'param.limitScore')) return
  // Only explicit edits update scene defaults; hydration must not overwrite them.
  emit('picture-match-param-change', { ...item, value: String(value ?? ''), defaultValue: String(value ?? '') })
}
const editor = inject(flowEditorKey, null)
const conditionFlowData = computed(() => (editor?.nodes?.value || [])
  .filter(node => node.data?.flowData?.actionId)
  .map(node => ({ ...node.data.flowData, configObject: node.data.configObject })))

const isAreaAlarmAction = computed(
  () =>
    (props.actionDetail?.actionId || props.actionDetail?.id) === 'BA_00005'
)
const originalAreaParams = isAreaAlarmAction.value
  ? _.cloneDeep(props.configObject?.params || [])
  : []
const originalAreaWebConfig = isAreaAlarmAction.value
  ? _.cloneDeep(props.configObject?.webConfig || {})
  : {}
const originalAreaHistory = originalAreaWebConfig.inactiveAreaRule || {}
let areaHistory = originalAreaWebConfig.inactiveAreaRule
const areaSceneFields = new Map(isAreaAlarmAction.value ? props.sceneParams.map(field => [field.key, field]) : [])
const areaRuleUiType = ref(AREA_RULE_UI_TYPES.TARGET_LIMIT)
const areaRulePurpose = ref('alarm')

const areaAlarmRuleOptions = computed(() => [
  { label: t('flow.areaRule.types.targetLimit'), value: AREA_RULE_UI_TYPES.TARGET_LIMIT },
  { label: t('flow.areaRule.types.tripwire'), value: AREA_RULE_UI_TYPES.TRIPWIRE },
  { label: t('flow.areaRule.types.direction'), value: AREA_RULE_UI_TYPES.DIRECTION },
  { label: t('flow.areaRule.types.duration'), value: AREA_RULE_UI_TYPES.DURATION },
  { label: t('flow.areaRule.types.presence'), value: AREA_RULE_UI_TYPES.PRESENCE }
])
const areaStatisticsRuleOptions = computed(() => [
  { label: t('flow.areaRule.types.areaCount'), value: AREA_RULE_UI_TYPES.AREA_COUNT },
  { label: t('flow.areaRule.types.passFlow'), value: AREA_RULE_UI_TYPES.PASS_FLOW }
])

const areaRuleTypeOptions = computed(() => {
  if (areaRuleUiType.value === AREA_RULE_UI_TYPES.UNKNOWN) {
    return [{
      label: t('flow.areaRule.types.unknown'),
      value: AREA_RULE_UI_TYPES.UNKNOWN
    }]
  }
  const options =
    areaRulePurpose.value === 'statistics'
      ? [...areaStatisticsRuleOptions.value]
      : [...areaAlarmRuleOptions.value]
  if (areaRuleUiType.value === AREA_RULE_UI_TYPES.LEGACY_TARGET_LIMIT) {
    options.unshift({
      label: t('flow.areaRule.types.legacyTargetLimit'),
      value: AREA_RULE_UI_TYPES.LEGACY_TARGET_LIMIT
    })
  }
  return options
})

const currentAreaParams = computed(() =>
  paramConfigs.value
    .filter((item) => item?.key)
    .map((item) => ({ key: item.key, value: item.value }))
)
const areaRuleSummary = computed(() =>
  buildAreaRuleSummary(currentAreaParams.value, areaRuleUiType.value, t)
)

// Get instance
const { proxy } = getCurrentInstance()
const $API = proxy.$API

// Refs
const conditionRef = ref(null)

// Data
const specialTypes = ref([
  'labelFilterList',
  'labelList',
  'labelAdjust',
  'labelTargetLimit',
  'taskList'
])
const condition = ref(null)
const value = ref('')
const options = ref([])
const paramConfigs = ref([])
const tableData = ref([1, 2, 3])
const atomicModelList = ref([])
const selectedAtomic = ref({})
const isDetectorNode = computed(() => ['AA_00001', 'PA_00001'].includes(props.actionDetail.actionId))
const inferenceInputSize = ref(props.configObject?.params?.find(param => param.key === 'inputSize')?.value || '')
const inferenceSizeId = `inference-size-${v4()}`
const inferenceSizeOptions = computed(() => inputSizeOptions(selectedAtomic.value))
const inferenceSizeValid = computed(() => isInputSizeValid(selectedAtomic.value, inferenceInputSize.value))
const selectedTrackAtomic = ref({})
const labelFilterList = ref([])
const labelList = ref([])
const categoriesLabelList = ref([])
const selectedBehaviorFilters = ref([])
const availableBehaviorFilters = computed(() => behaviorFilterOptions(
  props.atomicList, editor?.edges?.value, props.actionDetail.flowActionId
))
const targetLabelArr = ref([
  {
    atomicCode: '',
    labelCode: '',
    labelName: '',
    sideMinIsEnable: '0',
    collapse: true,
    confidenceValue: '1'
  }
])
const modelSelectType = ref('')
// 挂载时快照保存的 labelList，用于回显 used 判定，避免被后续 config-change 异步覆盖成空导致丢勾
const savedWebLabelList = ref([])
// 标记 modelSelect 的算法清单是否已加载完成；未完成前不向上 emit config，避免空 labelList 覆盖已保存配置
const modelListLoaded = ref(false)
const labelFilterListType = ref(false)
const labelAdjustType = ref(false)
const labelListType = ref(false)
const trackSelectType = ref(false)
const conditionType = ref(false)
const treeSelectData = ref([])
const modelDisplaySources = ref(new Map())
const modelFilterQuery = ref('')
const trackFilterQuery = ref('')
let modelDisplayRequest = 0
let modelListRequest = 0
const graphCandidateRequest = createLatestRequest()
const graphCandidateStatus = ref('pending')
const graphCandidateResult = ref(null)
const graphAdditionalModels = ref([])
let disposed = false

const modelDisplay = (model) => resolvePresetModelDisplay(
  withModelDisplaySource(model, modelDisplaySources.value), currentLocale.value
)
const modelDisplayLabel = (model) =>
  `${modelDisplay(model).title}（${model.atomicCode ?? model.modelCode}）`
const matchesModelSearch = (display, query) =>
  !query || String(display.searchText || '').toLowerCase().includes(query)
const filterModelOptions = (query) => { modelFilterQuery.value = String(query || '').trim().toLowerCase() }
const filterTrackOptions = (query) => { trackFilterQuery.value = String(query || '').trim().toLowerCase() }
const filteredModelOptions = computed(() => {
  const detector = modelSelectType.value.split('_').slice(1).join('_') === 'detector'
  const candidates = detector
    ? graphModelOptions(atomicModelList.value, graphAdditionalModels.value, graphCandidateResult.value, graphCandidateStatus.value)
    : atomicModelList.value.map(model => ({ model, disabled: false, reason: '' }))
  return candidates.map(candidate => {
    const display = modelDisplay(candidate.model)
    const reason = candidate.reason?.startsWith('validate.') ? t(candidate.reason) : candidate.reason
    return { ...candidate, reason, display, label: `${display.title}（${candidate.model.atomicCode}）` }
  }).filter(option => matchesModelSearch(option.display, modelFilterQuery.value))
})
const filteredTrackOptions = computed(() => options.value.map(option => {
  const model = props.atomicList.find(item => item.atomicCode === option.value)
  const display = modelDisplay(model || { atomicCode: option.value, atomicName: option.name })
  return { ...option, display, label: model ? `${display.title}（${model.atomicCode}）` : option.name }
}).filter(option => matchesModelSearch(option.display, trackFilterQuery.value)))
const displayTreeSelectData = computed(() => treeSelectData.value.map(root => ({
  ...root,
  label: t('common.all'),
  children: root.children.map(group => {
    const model = props.atomicList.find(item => item.atomicCode === group.id)
    return model ? { ...group, label: modelDisplayLabel(model) } : group
  })
})))
const needsModelDisplaySources = computed(() => paramConfigs.value.some(item =>
  item.type?.includes('modelSelect') || [
    'trackSelect', 'labelFilterList', 'labelAdjust', 'labelList', 'labelTargetLimit', 'labelsSelect'
  ].includes(item.type)
))
const refreshModelDisplaySources = async () => {
  const request = ++modelDisplayRequest
  modelDisplaySources.value = new Map()
  const isCurrent = () => !disposed && request === modelDisplayRequest
  const sources = await loadModelDisplaySources($API, isCurrent)
  if (isCurrent()) modelDisplaySources.value = sources
}
const handleModelSelectVisibility = (visible, track = false) => {
  if (visible) refreshModelDisplaySources()
  else if (track) trackFilterQuery.value = ''
  else modelFilterQuery.value = ''
}
// Refresh when referenced models change, not when only their selected labels do.
watch(() => JSON.stringify([
  props.actionDetail?.flowActionId,
  props.atomicList.map(item => [item.atomicCode, item.atomicName])
]), () => {
  if (formReady.value && needsModelDisplaySources.value) refreshModelDisplaySources()
})
const labelTargetLimitType = ref(false)
const warnConditions = computed(() => [
  {
    labelI18nKey: 'glossary.warnLtTarget',
    value: '0'
  },
  {
    labelI18nKey: 'glossary.warnGtTarget',
    value: '1'
  },
  {
    labelI18nKey: 'glossary.warnLeTarget',
    value: '2'
  },
  {
    labelI18nKey: 'glossary.warnGeTarget',
    value: '3'
  },
  {
    labelI18nKey: 'glossary.warnEqTarget',
    value: '4'
  }
])
const targetLimitLabelArr = ref([
  {
    atomicCode: '',
    labelCode: '',
    labelName: '',
    targetCondition: '',
    targetNum: '',
    collapse: true
  }
])

const fromData = ref([])
const toData = ref([])
const transferRef = ref(null)
const formReady = ref(false)

// Lifecycle
onMounted(() => {
  const params = JSON.parse(props.actionDetail.inputParamConfig)
  params.forEach((item, index) => {
    // Nonempty scene defaults override node params during picture execution.
    const sceneDefault = (isPairThreshold(item) || (isPictureLibraryMatch.value &&
      (isPictureMatchLibrary(item) || item.key === 'param.limitScore')))
      ? props.sceneParams.find(param => param.key === item.key)?.defaultValue
      : undefined
    const input = sceneDefault !== undefined && sceneDefault !== null && (isPairThreshold(item) || String(sceneDefault) !== '')
      ? { value: sceneDefault }
      : _.find(props.configObject?.params, { key: item.key }) ||
        _.find(props.configObject?.webConfig?.metaDataParams, { key: item.key }) ||
        _.find(originalAreaHistory.params, { key: item.key }) ||
        _.find(originalAreaHistory.metaDataParams, { key: item.key })
    if (input) {
      paramConfigs.value.push({
        ...item,
        value: input.value ?? input.defaultValue ?? item.defaultValue ?? ''
      })
    } else {
      paramConfigs.value.push({
        ...item,
        value: item.defaultValue || ''
      })
    }

    item.key === 'data' && getAudioFile(index)
    if (item.key === 'deviceSN' || item.key === 'audioDeviceId') {
      getAudioDevice(index)
    }
  })

  if (isAreaAlarmAction.value) {
    const savedRule = originalAreaParams.some(field => field.key === 'areaAlarmType')
    areaRuleUiType.value = inferAreaRuleUiType(savedRule ? originalAreaParams : currentAreaParams.value)
    areaRulePurpose.value = getAreaRulePurpose(areaRuleUiType.value)
  }

  const modelSelect = _.find(paramConfigs.value, function (obj) {
    return obj.type.includes('modelSelect')
  })
  if (modelSelect) {
    modelSelectType.value = modelSelect.type
    if (modelSelect.type.split('_').slice(1).join('_') === 'detector') refreshGraphCandidates()
    // 快照保存的 labelList，供 getModelSelectList 回显 used（响应式 props 会被异步 config-change 覆盖）
    savedWebLabelList.value =
      _.get(props.configObject, 'webConfig.labelList', []) || []
    if (modelSelect.value) {
      getModelSelectList(modelSelect.value, modelSelect.type)
    } else {
      getModelSelectList('', modelSelect.type)
    }
  } else {
    // 非 modelSelect 表单无需等待清单加载，直接放行 emit
    modelListLoaded.value = true
  }

  const labelFilterListItem = _.find(paramConfigs.value, {
    type: 'labelFilterList'
  })
  if (labelFilterListItem) {
    labelFilterListType.value = true
    labelFilterList.value = props.atomicList
    if (isVideoCategoryFilter.value) {
      selectedBehaviorFilters.value = readBehaviorFilters(props.configObject?.params)
    }
    const targetLabelArrTemp = []
    props.configObject?.webConfig?.labelFilterList?.forEach(
      (item) => {
        targetLabelArrTemp.push({
          ...item,
          collapse: true
        })
      }
    )
    if (targetLabelArrTemp.length > 0) {
      targetLabelArr.value = targetLabelArrTemp
    }
  }

  const labelAdjust = _.find(paramConfigs.value, {
    type: 'labelAdjust'
  })
  if (labelAdjust) {
    labelAdjustType.value = true
    labelFilterList.value = props.atomicList
    const targetLabelArrTemp = []
    props.configObject.params.forEach((item) => {
      if (item.key.includes('preParam.confidence'))
        targetLabelArrTemp.push({
          labelCode: item.key.split('.')[2],
          confidenceValue: item.value,
          collapse: true
        })
    })
    if (targetLabelArrTemp.length > 0) {
      targetLabelArr.value = targetLabelArrTemp
    }
  }

  const labelListItem = _.find(paramConfigs.value, {
    type: 'labelList'
  })
  if (labelListItem) {
    labelListType.value = true
    labelFilterList.value = props.atomicList
  }

  const trackSelect = _.find(paramConfigs.value, { type: 'trackSelect' })
  if (trackSelect) {
    trackSelectType.value = true
    if (trackSelect.value) {
      const result = _.find(props.atomicList, {
        atomicCode: trackSelect.value
      })
      if (result) {
        selectedTrackAtomic.value = result
      } else {
        selectedTrackAtomic.value = null
        trackSelect.value = ''
      }
    }
    props.atomicList.forEach((item) => {
      options.value.push({
        name: `${item.atomicName}（${item.atomicCode}）`,
        value: item.atomicCode
      })
    })
  }

  const labelTargetLimit = _.find(paramConfigs.value, {
    type: 'labelTargetLimit'
  })
  if (labelTargetLimit) {
    labelTargetLimitType.value = true
    const targetLimitLabelArrTemp = []
    const resultTargetTypeArr = _.filter(
      props.configObject.params,
      (item) => {
        return item.key.startsWith('areaLimitTargetType')
      }
    )
    const resultTargetCountArr = _.filter(
      props.configObject.params,
      (item) => {
        return item.key.startsWith('areaLimitTargetCount')
      }
    )
    const allLabelCodes = []
    props.atomicList.forEach((item) => {
      item.labelList.forEach((label) => {
        allLabelCodes.push(label.class_name)
      })
    })
    resultTargetTypeArr.forEach((item) => {
      if (allLabelCodes.includes(item.key.split('.')[1])) {
        targetLimitLabelArrTemp.push({
          atomicCode: '',
          labelCode: item.key.split('.')[1],
          labelName: '',
          targetCondition: item.value,
          targetNum: '',
          collapse: true
        })
      }
    })
    targetLimitLabelArrTemp.forEach((item) => {
      const resultTargetCount = _.find(resultTargetCountArr, {
        key: 'areaLimitTargetCount.' + item.labelCode
      })
      if (resultTargetCount) {
        item.targetNum = resultTargetCount.value
      }
    })
    if (targetLimitLabelArrTemp.length > 0) {
      targetLimitLabelArr.value = targetLimitLabelArrTemp
    }
  }

  const labelsSelect = _.find(paramConfigs.value, { type: 'labelsSelect' })
  if (labelsSelect) {
    handleTreeSelectData()
  }

  const conditionItem = _.find(paramConfigs.value, { type: 'condition' })
  if (conditionItem) {
    conditionType.value = true
    if (
      !props.configObject?.condition ||
      Object.keys(props.configObject.condition).length === 0
    ) {
      condition.value = {
        key: v4().slice(0, 8),
        level: 1,
        type: null,
        keyL: null,
        keyR: null,
        list: [],
        showTools: false
      }
    } else {
      condition.value = props.configObject.condition
    }
  }

  const taskList = _.find(paramConfigs.value, { type: 'taskList' })
  if (taskList) {
    getChannelList(taskList.value)
  }
  formReady.value = true
  if (needsModelDisplaySources.value) refreshModelDisplaySources()
})

const atomicListRef = toRef(props, 'atomicList')

const emitConfigChange = _.debounce(() => {
  if (!formReady.value) return
  // modelSelect 表单在算法清单加载完成前不向上同步，否则会用空 labelList 覆盖已保存的配置
  if (modelSelectType.value && !modelListLoaded.value) return
  const config = submitForm()
  if (config) emit('config-change', config)
}, 100)

onBeforeUnmount(() => {
  disposed = true
  modelDisplayRequest += 1
  modelListRequest += 1
  graphCandidateRequest.invalidate()
  emitConfigChange.cancel()
})

const getAudioFile = (index) => {
  const params = {
    pageNum: 1,
    pageSize: 1000
  }
  $API.queryAudioFile(params).then((res) => {
    const { resData } = res || {}
    const options = (resData?.audioFileList || []).map((item) => ({
      name: item.fileName,
      value: item.fileId
    }))
    if (paramConfigs.value[index]) {
      paramConfigs.value[index].options = options
    }
  })
}

const getAudioDevice = (index) => {
  const params = {
    checkAlive: false,
    pageNum: 1,
    pageSize: 1000
  }
  $API.queryAudioDevice(params).then((res) => {
    const { resData } = res || {}
    const options = (resData?.audioDevList || []).map((item) => ({
      name: item.name,
      value: item.devId
    }))
    if (paramConfigs.value[index]) {
      paramConfigs.value[index].options = options
    }
  })
}

const getChannelList = (toValue) => {
  let checkedChannel = []
  if (toValue) {
    try {
      checkedChannel = JSON.parse(toValue)
    } catch (e) {
      checkedChannel = []
    }
  }
  const params = {
    pageSize: 1000,
    pageNum: 1,
    channelStatus: -1
  }
  $API.getChannelList(params).then((res) => {
    const { resData } = res || {}
    const fromList = []
    const toList = []
    ;(resData?.rows || []).forEach((item) => {
      const channelId = String(item.videoChannelId || '')
      const channelName = item.channelName || ''
      const fromChildren = []
      const toChildren = []
      ;(item?.taskList || []).forEach((task) => {
        const algorithmId = String(task.algorithmId || '')
        const node = {
          id: `${channelId}-${algorithmId}`,
          parentId: channelId,
          label: task.algorithmName,
          channelId,
          algorithmId,
          children: []
        }
        const hit = _.find(
          checkedChannel,
          (c) =>
            String(c?.channelId || '') === channelId &&
            String(c?.algorithmId || '') === algorithmId
        )
        if (hit) {
          toChildren.push(node)
        } else {
          fromChildren.push(node)
        }
      })
      if (fromChildren.length) {
        fromList.push({
          id: channelId,
          parentId: '0',
          label: channelName,
          children: fromChildren
        })
      }
      if (toChildren.length) {
        toList.push({
          id: channelId,
          parentId: '0',
          label: channelName,
          children: toChildren
        })
      }
    })
    fromData.value = fromList
    toData.value = toList
  })
}

// 统计叶子节点数量
const countLeafNodes = (data) => {
  let count = 0
  if (!data || !Array.isArray(data)) return 0
  data.forEach((node) => {
    // 判断是否为叶子节点（没有children或children为空数组）
    if (
      !node.children ||
      !Array.isArray(node.children) ||
      node.children.length === 0
    ) {
      count++
    } else {
      // 递归统计子节点
      count += countLeafNodes(node.children)
    }
  })
  return count
}

const handleAdd = () => {
  const list = collectAlarmAlgorithms(toData.value)
  const param = _.find(paramConfigs.value, (item) =>
    isAlarmAlgorithmsKey(item?.key)
  )
  if (param) {
    param.value = JSON.stringify(list)
  }
}

const handleremove = () => {
  const list = collectAlarmAlgorithms(toData.value)
  const param = _.find(paramConfigs.value, (item) =>
    isAlarmAlgorithmsKey(item?.key)
  )
  if (param) {
    param.value = JSON.stringify(list)
  }
}

// The server checks graph/host model identity; the client never infers admission.
const refreshGraphCandidates = async () => {
  const request = graphCandidateRequest.next()
  graphCandidateStatus.value = 'pending'
  graphAdditionalModels.value = []
  try {
    const context = { ...props.graphContext }
    if (!context.sceneId || !context.category || !context.targetNodeId || !context.algorithmProcessdata) throw new Error('missing graph context')
    const response = await $API.queryGraphModelCandidates(context)
    if (disposed || !graphCandidateRequest.current(request)) return
    const result = response?.resData
    if (response?.resCode !== 1 || !result || typeof result.passthrough !== 'boolean' || !Array.isArray(result.allowed) || !Array.isArray(result.allowedModels) || !Array.isArray(result.denied)) throw new Error('invalid admission response')
    let models = []
    if (!result.passthrough) {
      // Permitted native metadata is supplied by the server after checking
      // the trusted reference; never replace it with a same-code user model.
      models = allowedAdditionalModels(result.allowedModels, result)
      const all = await $API.atomicModelList({ modelName: '', modelType: '', filePath: '' }).catch(() => null)
      if (disposed || !graphCandidateRequest.current(request)) return
      const deniedCodes = new Set(result.denied.map(item => String(item.modelCode)))
      const unavailable = all?.resCode === 1 && Array.isArray(all?.resData?.list)
        ? all.resData.list.filter(item => deniedCodes.has(String(item.atomicCode))) : []
      models = [...models, ...unavailable]
    }
    if (disposed || !graphCandidateRequest.current(request)) return
    graphCandidateResult.value = result
    graphAdditionalModels.value = models
    graphCandidateStatus.value = 'ready'
  } catch (_) {
    if (!disposed && graphCandidateRequest.current(request)) {
      graphCandidateResult.value = null
      graphAdditionalModels.value = []
      graphCandidateStatus.value = 'error'
    }
  }
}
watch(() => JSON.stringify(props.graphContext), () => {
  if (modelSelectType.value.split('_').slice(1).join('_') === 'detector') refreshGraphCandidates()
})

// Methods
const getModelSelectList = (code, type) => {
  const request = ++modelListRequest
  const arr = type.split('_')
  const params = {
    modelName: '',
    modelType: '',
    filePath: ''
  }
  if (arr.length > 1) {
    params.modelType = arr.slice(1).join('_')
  }

  // Existing local VLM tasks can bind any supported native VLM model.
  const needMergeLocalVlm = (params.modelType === 'qwen3vl')

  const fetchList = (mt) => {
    return $API.atomicModelList({ ...params, modelType: mt }).then((res) => {
      return res?.resData?.list || []
    })
  }

  const promises = [fetchList(params.modelType)]
  if (needMergeLocalVlm) {
    promises.push(fetchList('qwen3_5'), fetchList('laya_v'))
  }

  Promise.all(promises).then((results) => {
    if (disposed || request !== modelListRequest) return
    const merged = results.flat()
    atomicModelList.value = merged
    console.log(atomicModelList.value, '-llllllll')
    const atomic = _.find(atomicModelList.value, {
      atomicCode: code
    })
    if (atomic) {
      selectedAtomic.value = atomic
      if (isDetectorNode.value && !inferenceInputSize.value)
        inferenceInputSize.value = defaultInputSizeValue(atomic)
      let labelListTemp = []

      if (type === 'modelSelectCategories_classify') {
        if (!atomic.categories) return
        labelListTemp = JSON.parse(atomic.categories)
        atomic.label && (categoriesLabelList.value = JSON.parse(atomic.label))
      } else {
        if (!atomic.label) return
        labelListTemp = JSON.parse(atomic.label)
      }
      labelListTemp &&
        labelListTemp.forEach((item) => {
          // 用挂载时的快照判定 used，避免被异步 config-change 覆盖成空导致回显丢勾
          const flag = _.find(savedWebLabelList.value, {
            class_name: item.class_name
          })
          labelList.value.push({
            ...item,
            used: flag ? true : false
          })
        })
    }
  }).finally(() => {
    // 算法清单加载完成（含未命中 atomic 的提前 return / 请求失败），解除 emit 门控
    if (!disposed && request === modelListRequest) modelListLoaded.value = true
  })
}

// 隐藏的参数 key 列表（保留后端接口，前端不展示）
const hiddenParamKeys = ['alarmProperty']
const areaRuleTechnicalKeys = [
  'areaAlarmType',
  'countBreakAreaType',
  'detectBreakAreaType',
  'param.targetCalcType'
]

const resolveParamText = (item, field) => {
  if (isAreaAlarmAction.value) {
    const text = getAreaRuleFieldText(item?.key, t)
    if (text?.[field]) return text[field]
  }
  return resolveI18nText(item, field)
}

const resolveParamOptionLabel = (item, option) => {
  const fallback = resolveI18nOptionLabel(option)
  if (!isAreaAlarmAction.value) return fallback
  return getAreaRuleOptionLabel(item?.key, option?.value, fallback, t)
}

const syncAreaRuleParams = (type) => {
  const patched = applyAreaRuleUiType(currentAreaParams.value, type)
  patched.forEach((param) => {
    const target = _.find(paramConfigs.value, { key: param.key })
    if (target) target.value = param.value
  })
}

const handleAreaRulePurposeChange = (purpose) => {
  const nextType =
    purpose === 'statistics'
      ? AREA_RULE_UI_TYPES.AREA_COUNT
      : AREA_RULE_UI_TYPES.TARGET_LIMIT
  areaRuleUiType.value = nextType
  syncAreaRuleParams(nextType)
}

const handleAreaRuleTypeChange = (type) => {
  areaRulePurpose.value = getAreaRulePurpose(type)
  syncAreaRuleParams(type)
}

const isDependsOnSatisfied = (obj, visited = new Set()) => {
  if (!obj?.dependsOn || obj.dependsOn.key === '') return true
  if (visited.has(obj.key)) return false
  visited.add(obj.key)
  const dependsOn = _.find(paramConfigs.value, { key: obj.dependsOn.key })
  if (!dependsOn || !matchesParamDependency(obj, dependsOn.value)) return false
  return isDependsOnSatisfied(dependsOn, visited)
}

const showFormItem = (obj) => {
  if (isPictureMatchLibrary(obj)) {
    const kind = paramConfigs.value.find(item => item.key === 'match.libraryType')?.value || 'face'
    return obj.key === (kind === 'body' ? 'param.workClothesSet' : 'param.faceSet') && isDependsOnSatisfied(obj)
  }
  if (isAreaAlarmAction.value && areaRuleTechnicalKeys.includes(obj.key)) {
    return false
  }
  if (
    isAreaAlarmAction.value &&
    obj.key === 'targetCountChange' &&
    areaRuleUiType.value !== AREA_RULE_UI_TYPES.AREA_COUNT
  ) {
    return false
  }
  if (obj.level === '2' && obj.type !== 'visualQuestions' && !isPairThreshold(obj) && !(isPictureLibraryMatch.value && obj.key === 'param.limitScore')) return false
  if (hiddenParamKeys.includes(obj.key)) return false
  return isDependsOnSatisfied(obj)
}

const handleTreeSelectData = () => {
  let treeData = []
  props.atomicList.forEach((item) => {
    let children = []
    item.labelList.forEach((label) => {
      children.push({
        id: label.class_name,
        label: `${label.nameCN}（${label.class_name}）`
      })
    })
    treeData.push({
      id: item.atomicCode,
      label: `${item.atomicName}（${item.atomicCode}）`,
      children
    })
  })
  treeSelectData.value = [
    {
      id: '0',
      label: t('common.all'),
      children: treeData
    }
  ]
}

const modelSelectChange = (val) => {
  labelList.value = []
  const atomic = _.find([...graphAdditionalModels.value, ...atomicModelList.value], { atomicCode: val })
  if (!atomic) return
  if (!atomicModelList.value.some(model => String(model.atomicCode) === String(val))) atomicModelList.value.push(atomic)
  selectedAtomic.value = atomic
  if (isDetectorNode.value)
    inferenceInputSize.value = defaultInputSizeValue(atomic)

  let labelListTemp = []
  if (modelSelectType.value === 'modelSelectCategories_classify') {
    if (atomic.categories) {
      labelListTemp = JSON.parse(atomic.categories)
      atomic.label && (categoriesLabelList.value = JSON.parse(atomic.label))
    }
  } else {
    if (atomic.label) {
      labelListTemp = JSON.parse(atomic.label)
    }
  }
  labelListTemp &&
    labelListTemp.forEach((item) => {
      labelList.value.push({
        ...item,
        used: false
      })
    })
  emitAtomicUpdate()
}

const trackSelectChange = (val) => {
  const select = _.find(props.atomicList, { atomicCode: val })
  selectedTrackAtomic.value = select
}

const toggleCollapse = (obj) => {
  obj.collapse = !obj.collapse
}

// 向编排实时同步 atomicList（位置、原子信息、选中的标签）
const emitAtomicUpdate = () => {
  const resultFilter = (labelList.value || [])
    .filter((i) => i.used)
    .map((i) => ({
      ...i
    }))
  const position = props.actionDetail?.flowActionId
  const atomicCode =
    selectedAtomic.value?.atomicCode || selectedAtomic.value?.modelCode || ''
  const atomicName =
    selectedAtomic.value?.atomicName || selectedAtomic.value?.modelName || ''
  if (position && (atomicCode || resultFilter.length)) {
    editor?.updateAtomic({
      position,
      atomicCode,
      atomicName,
      labelList: resultFilter,
      behaviorScores: selectedAtomic.value?.behaviorScores
    })
  }
}

watch(
  () => labelList.value.map((i) => i.used),
  () => {
    emitAtomicUpdate()
  },
  { deep: true }
)

watch(
  atomicListRef,
  (val) => {
    if (labelFilterListType.value || labelAdjustType.value || labelListType.value) {
      labelFilterList.value = Array.isArray(val) ? val : []
    }
    if (trackSelectType.value) {
      options.value = []
      ;(Array.isArray(val) ? val : []).forEach((item) => {
        options.value.push({
          name: `${item.atomicName}（${item.atomicCode}）`,
          value: item.atomicCode
        })
      })
    }
  },
  { deep: true, immediate: true }
)

watch(
  [
    paramConfigs,
    inferenceInputSize,
    targetLabelArr,
    selectedBehaviorFilters,
    targetLimitLabelArr,
    condition,
    labelList,
    selectedAtomic,
    selectedTrackAtomic,
    toData
  ],
  () => {
    emitConfigChange()
  },
  { deep: true }
)

const addTargetLabel = (type) => {
  if (type === 'labelTargetLimit') {
    targetLimitLabelArr.value.push({
      atomicCode: '',
      labelCode: '',
      labelName: '',
      targetCondition: '',
      targetNum: '',
      collapse: true
    })
  } else {
    targetLabelArr.value.push({
      atomicCode: '',
      labelCode: '',
      labelName: '',
      position: '',
      sideMinIsEnable: '0',
      confidenceValue: '1',
      collapse: true
    })
  }
}

const deleteTargetLabel = (index, type) => {
  if (type === 'labelTargetLimit') {
    if (targetLimitLabelArr.value.length == 1) {
      targetLimitLabelArr.value[0] = {
        atomicCode: '',
        labelCode: '',
        labelName: '',
        targetCondition: '',
        targetNum: '',
        collapse: true
      }
    } else {
      targetLimitLabelArr.value.splice(index, 1)
    }
  } else {
    if (targetLabelArr.value.length == 1) {
      targetLabelArr.value[0] = {
        atomicCode: '',
        labelCode: '',
        labelName: '',
        sideMinIsEnable: '0',
        confidenceValue: '1',
        collapse: true
      }
    } else {
      targetLabelArr.value.splice(index, 1)
    }
  }
}

const collapseSelectChange = (item, type) => {
  if (type === 'labelTargetLimit') {
    item.targetCondition = ''
    item.targetNum = ''
  } else {
    const result = _.find(labelFilterList.value, (obj) =>
      _.some(obj.labelList, { class_name: item.labelCode })
    )
    const specificObject = _.find(result.labelList, {
      class_name: item.labelCode
    })
    if (specificObject) {
      item.position = specificObject.position
      item.labelName = specificObject.nameCN
      item.atomicCode = specificObject.atomicCode
    }
  }
}

const onClick = (obj) => {
  console.log(obj, '=======')
  if (obj.type === 1) {
    if (obj.onNode?.list?.length !== 0) {
      const list = obj.onNode.list
      list.push({
        key: v4().slice(0, 8),
        keyL: null,
        keyR: null,
        list: [],
        type: null,
        showTools: false,
        level: obj.onNode.level + 1
      })
      obj.onNode.list = list
    } else {
      const list = [
        {
          ...obj.onNode,
          level: obj.onNode.level + 1
        },
        {
          key: v4().slice(0, 8),
          keyL: null,
          keyR: null,
          type: null,
          list: [],
          showTools: false,
          level: obj.onNode.level + 1
        }
      ]
      obj.onNode.list = list
      obj.onNode.keyL = null
      obj.onNode.keyR = null
      obj.onNode.type = 2
      obj.onNode.key = null
    }
  } else if (obj.type === 2) {
    const list = obj.onNode.list
    list.push({
      key: v4().slice(0, 8),
      keyL: null,
      keyR: null,
      type: null,
      list: [],
      showTools: false,
      level: obj.onNode.level + 1
    })
    obj.onNode.list = list
  } else if (obj.type === 99) {
    if (condition.value.list.length === 0) {
      condition.value = {
        key: v4().slice(0, 8),
        keyL: null,
        keyR: null,
        type: null,
        list: [],
        showTools: false,
        level: 1
      }
    } else {
      removeObject(condition.value.list, obj.onNode.key)
      mergeList(condition.value)
    }
  }

  console.log(condition.value)
}

const removeObject = (obj, targetKey) => {
  for (let i = obj.length - 1; i >= 0; i--) {
    if (obj[i].key === targetKey) {
      obj.splice(i, 1)
    } else if (obj[i].list) {
      removeObject(obj[i].list, targetKey)
    }
  }
}

const mergeList = (obj) => {
  if (obj.list && obj.list.length === 1) {
    obj.key = obj.list[0].key ? obj.list[0].key : v4().slice(0, 8)
    obj.type = obj.list[0].type
    if (obj.list[0].list.length > 1) {
      obj.list = obj.list[0].list
      obj.list.forEach((item) => {
        item.level--
      })
    } else {
      obj.keyL = obj.list[0].keyL
      obj.keyR = obj.list[0].keyR
      obj.rightType = obj.list[0]?.rightType ? obj.list[0].rightType : ''
      obj.list = []
    }
  } else {
    obj.list.forEach((item) => {
      mergeList(item)
    })
  }
}

const submitForm = () => {
  if (isAreaAlarmAction.value && areaRuleUiType.value === AREA_RULE_UI_TYPES.UNKNOWN) {
    // A newer rule can use these keys differently. Only update the shared region.
    const saved = _.cloneDeep(props.configObject)
    const region = paramConfigs.value.find(field => field.key === 'inputAreaType')
    const previous = saved.params?.find(field => field.key === 'inputAreaType')
    if (previous && region) previous.value = region.value
    if (!previous && region && region.value !== region.defaultValue) {
      saved.params.push({ key: region.key, value: region.value })
    }
    return saved
  }
  const configObject = {
    webConfig: {
      labelList: [],
      labelFilterList: [],
      metaDataParams: [],
      atomic: {}
    },
    params: []
  }
  if (isDetectorNode.value && inferenceInputSize.value)
    configObject.params.push({ key: 'inputSize', value: inferenceInputSize.value })
  paramConfigs.value.forEach((item) => {
    if (item.key && item.key !== 'condition' && item.level !== '2') {
      if (item.dependsOn && item.dependsOn.key) {
        const dependsOn = _.find(configObject.params, {
          key: item.dependsOn.key
        })
        if (dependsOn && matchesParamDependency(item, dependsOn.value)) {
          configObject.params.push({ key: item.key, value: item.value })
        } else {
          targetLabelArr.value = []
        }
      } else {
        if (isAlarmAlgorithmsKey(item.key)) {
          configObject.params.push({
            key: item.key,
            value: JSON.stringify(collectAlarmAlgorithms(toData.value))
          })
        } else {
          configObject.params.push({ key: item.key, value: item.value })
        }
      }
    }
  })

  if (modelSelectType.value) {
    const filter = _.filter(labelList.value, { used: true })
    const resultFilter = []
    filter.forEach((item) => {
      resultFilter.push({
        ...item,
        position: props.actionDetail.flowActionId,
        atomicCode: selectedAtomic.value.atomicCode
      })
      configObject.webConfig.metaDataParams.push(
        {
          key: `aiParam.${item.class_name}.confidence`,
          value: '',
          name: t('glossary.labelConfidence', { name: item.nameCN }),
          defaultValue: '',
          description: t('glossary.labelConfidenceDesc', { name: item.nameCN }),
          type: 'text',
          regexpr: '',
          failedTip: t('validate.enterConfidence01'),
          level: '2',
          senior: 1
        },
        {
          key: `aiParam.${item.class_name}.confidenceConfig`,
          value: '',
          name: t('glossary.labelConfidenceOffset', { name: item.nameCN }),
          defaultValue: '0,0',
          description: t('glossary.labelConfidenceOffsetDesc', { name: item.nameCN }),
          type: 'confidenceConfig',
          regexpr: '',
          failedTip: '',
          level: '2',
          senior: 1
        }
      )
      if (modelSelectType.value === 'modelSelect_detector') {
        configObject.webConfig.metaDataParams.push({
          key: `aiParam.${item.class_name}.detPostion`,
          value: '0',
          name: t('glossary.labelDetMethod', { name: item.nameCN }),
          defaultValue: '0',
          description: t('glossary.detMethodDesc'),
          type: 'select',
          regexpr: '/^[0-2]$/',
          failedTip: t('validate.selectCorrectValue'),
          level: '2',
          senior: 0,
          options: [
            {
              name: t('glossary.detBottom'),
              value: '0'
            },
            {
              name: t('glossary.detCenter'),
              value: '1'
            },
            {
              name: t('glossary.detTop'),
              value: '2'
            }
          ]
        })
      }
    })
    configObject.webConfig.labelList = resultFilter
    if (Object.keys(selectedAtomic.value).length !== 0) {
      configObject.webConfig.atomic = {
        atomicCode: selectedAtomic.value.atomicCode,
        atomicName: selectedAtomic.value.atomicName,
        position: props.actionDetail.flowActionId,
        labelList: resultFilter
      }
      if (selectedAtomic.value.behaviorScores?.length) {
        configObject.webConfig.atomic.behaviorScores = selectedAtomic.value.behaviorScores
      }
      resultFilter.length &&
        (configObject.webConfig.atomic.categoriesLabelList =
          categoriesLabelList.value)
    }
  } else if (trackSelectType.value) {
    if (
      selectedTrackAtomic.value &&
      Object.keys(selectedTrackAtomic.value).length !== 0
    ) {
      const param = _.find(configObject.params, { key: 'motionStatus' })
      if (param.value == '1' || param.value == '2') {
        configObject.webConfig.metaDataParams = [
          {
            key: `aiParam.${selectedTrackAtomic.value.atomicCode}.frames`,
            value: '10',
            name: t('glossary.trackHistoryFrames', { name: selectedTrackAtomic.value.atomicName }),
            defaultValue: '10',
            description: t('glossary.trackHistoryFramesDesc'),
            type: 'text',
            regexpr: '/^([2-9]|[1-9][0-9]|100)$/',
            failedTip: t('validate.enterInt2to100'),
            level: '2',
            senior: 1
          },
          {
            key: `aiParam.${selectedTrackAtomic.value.atomicCode}.motion`,
            value: '80.0',
            name: t('glossary.stillThreshold', { name: selectedTrackAtomic.value.atomicName }),
            defaultValue: '80.0',
            description: t('glossary.stillThresholdDesc'),
            type: 'text',
            regexpr: '',
            failedTip: t('validate.enterDec1to99'),
            level: '2',
            senior: 1
          },
          {
            key: `aiParam.${selectedTrackAtomic.value.atomicCode}.trackDynamicMatch`,
            value: '2.3',
            name: t('glossary.trackRadius', { name: selectedTrackAtomic.value.atomicName }),
            defaultValue: '2.3',
            description: t('glossary.trackRadiusDesc'),
            type: 'text',
            regexpr: '',
            failedTip: t('validate.enterDec0to100'),
            level: '2',
            senior: 1
          }
        ]
      } else {
        configObject.webConfig.metaDataParams = [
          {
            key: `aiParam.${selectedTrackAtomic.value.atomicCode}.trackDynamicMatch`,
            value: '2.3',
            name: t('glossary.trackRadius', { name: selectedTrackAtomic.value.atomicName }),
            defaultValue: '2.3',
            description: t('glossary.trackRadiusDesc'),
            type: 'text',
            regexpr: '',
            failedTip: t('validate.enterDec0to100'),
            level: '2',
            senior: 1
          }
        ]
      }
    }
  } else if (labelFilterListType.value) {
    for (const descriptor of buildBehaviorFilterParams(
      selectedBehaviorFilters.value,
      availableBehaviorFilters.value,
      props.sceneParams,
      props.configObject?.params || [],
      t
    )) {
      const { key, value } = descriptor
      configObject.params.push({ key, value })
      configObject.webConfig.metaDataParams.push(descriptor)
    }
    targetLabelArr.value.forEach((item) => {
      configObject.webConfig.labelFilterList.push({
        ...item
      })

      if (item.sideMinIsEnable == '1') {
        configObject.webConfig.metaDataParams.push({
          key: `filter.${item.labelCode}.side.min`,
          value: '60',
          name: t('glossary.minLabelSize', { name: item.labelName }),
          defaultValue: '60',
          description: t('glossary.minLabelSizeDesc', { name: item.labelName }),
          type: 'text',
          regexpr:
            '/^(0|[1-9]|[1-9][0-9]|[1-9][0-9][0-9]|[1-9][0-9][0-9][0-9]|10000)$/',
          level: '2',
          failedTip: t('validate.enterInt0to10000')
        })
      }
    })
  } else if (labelAdjustType.value) {
    targetLabelArr.value.forEach((item) => {
      item.labelCode &&
        configObject.params.push({
          key: `preParam.confidence.${item.labelCode}`,
          value: item.confidenceValue
        })
    })
  } else if (conditionType.value) {
    configObject.condition = condition.value
  }
  if (labelTargetLimitType.value) {
    targetLimitLabelArr.value.forEach((item) => {
      if (item.labelCode) {
        configObject.params.push({
          key: `areaLimitTargetType.${item.labelCode}`,
          value: item.targetCondition
        })
        configObject.params.push({
          key: `areaLimitTargetCount.${item.labelCode}`,
          value: item.targetNum
        })
      }
    })
  }
  paramConfigs.value.forEach((item) => {
    if (item.level === '2') {
      if (isPictureMatchLibrary(item) && !showFormItem(item)) return
      if (item.dependsOn) {
        const dependsOn = _.find(configObject.params, {
          key: item.dependsOn.key
        })
        if (dependsOn && matchesParamDependency(item, dependsOn.value)) {
          configObject.webConfig.metaDataParams.push({
            ...item,
            position: props.actionDetail.flowActionId
          })
        }
      } else {
        configObject.webConfig.metaDataParams.push({
          ...item,
          position: props.actionDetail.flowActionId
        })
      }
    }
  })
  if (isAreaAlarmAction.value) {
    // A branch can be edited and then switched away before its first save.
    const savedRuntimeKeys = new Set([...originalAreaParams, ...(originalAreaHistory.params || [])].map(field => field.key))
    const branchEdits = paramConfigs.value
      .filter(field => field.level !== '2' && field.dependsOn?.key === 'areaAlarmType' &&
        (savedRuntimeKeys.has(field.key) || field.value !== field.defaultValue))
      .map(({ key, value }) => ({ key, value }))
    configObject.params = mergeParamsPreservingUnknown(
      originalAreaParams, mergeParamsPreservingUnknown(branchEdits, configObject.params)
    )
    configObject.webConfig = {
      ...originalAreaWebConfig,
      ...configObject.webConfig,
      labelList:
        configObject.webConfig.labelList.length > 0
          ? configObject.webConfig.labelList
          : originalAreaWebConfig.labelList || [],
      labelFilterList:
        configObject.webConfig.labelFilterList.length > 0
          ? configObject.webConfig.labelFilterList
          : originalAreaWebConfig.labelFilterList || [],
      metaDataParams: mergeParamsPreservingUnknown(
        originalAreaWebConfig.metaDataParams,
        configObject.webConfig.metaDataParams
      )
    }
    // Tab switches can remove a field from the scene before the final save.
    props.sceneParams.forEach(field => areaSceneFields.set(field.key, field))
    if (areaHistory) configObject.webConfig.inactiveAreaRule = areaHistory
    const saved = separateInactiveAreaRuleFields({ ...props.configObject, ...configObject }, paramConfigs.value, [...areaSceneFields.values()])
    areaHistory = saved.webConfig.inactiveAreaRule
    return saved
  }
  if (String(props.actionDetail.actionId || props.actionDetail.id || '').startsWith('P')) {
    configObject.webConfig.metaDataParams = configObject.webConfig.metaDataParams.filter(item => !String(item.key).endsWith('.detPostion'))
    if (labelFilterListType.value) {
      targetLabelArr.value.forEach(item => configObject.params.push({
        key: `filter.${item.labelCode}.side.min`, value: item.sideMinIsEnable == '1' ? '60' : '0'
      }))
    }
    // Picture execution does not have a channel form to materialize defaults.
    configObject.webConfig.metaDataParams.forEach(item => {
      const value = isPictureComparison.value ? (item.value ?? item.defaultValue) : (item.value || item.defaultValue)
      if (isPictureComparison.value) item.defaultValue = value
      if (value !== undefined && (value !== '' || isPictureMatchLibrary(item) || isPairThreshold(item)) && !configObject.params.some(param => param.key === item.key)) {
        configObject.params.push({ key: item.key, value: String(value) })
      }
    })
  }
  return configObject
}

// Expose methods
defineExpose({
  submitForm
})
</script>

<style lang="scss" scoped>
/* 滚动条滑块以外区域 */
::-webkit-scrollbar-track-piece {
  background-color: var(--bg-secondary); /* 设置滑块以外区域的背景颜色 */
}

.form-body {
  padding: 4px 0;
  min-width: 0;
}

.area-rule-overview {
  margin: 0 0 16px;
  padding: 12px;
  border: 1px solid var(--el-color-primary-light-9);
  border-radius: 8px;
  background: var(--flow-info-bg);
}

.area-rule-overview__title {
  margin-bottom: 12px;
  color: var(--text-primary);
  font-size: 14px;
  font-weight: 600;
}

.area-rule-summary {
  padding: 10px 12px;
  border-left: 3px solid var(--primary-color);
  border-radius: 4px;
  background: var(--bg-white);
  color: var(--text-primary);
  font-size: 13px;
  line-height: 1.6;
}

.area-rule-summary.is-warning {
  border-left-color: var(--warning-color);
  background: var(--flow-warning-bg);
}

.area-rule-summary__label {
  color: var(--text-primary);
  font-weight: 600;
}

.area-rule-summary__note {
  margin-top: 6px;
  color: var(--text-secondary);
}

.el-form-item {
  margin-bottom: 15px;
}

.form-flex {
  display: flex;
}

.form-content {
  width: 200px;
}

.model-select-option {
  height: auto;
  min-height: 34px;
  padding-top: 6px;
  padding-bottom: 6px;
  line-height: 20px;
}

.model-option-title,
.model-option-subtitle {
  display: block;
}

.model-option-subtitle {
  color: var(--text-secondary);
  font-size: 12px;
  font-weight: 400;
}

.select-table-body {
  color: var(--text-secondary);
  font-size: 14px;
  margin-bottom: 15px;
}

.select-table-title {
  padding-bottom: 10px;
}

.model-label-table {
  width: 100%;

  :deep(.el-table__cell) {
    padding: 7px 0;
  }

  :deep(.cell) {
    padding: 0 8px;
  }

  :deep(td.model-label-name .cell) {
    white-space: nowrap;
    word-break: normal;
    overflow-wrap: normal;
  }
}

.collapse-body {
  color: var(--text-secondary);
  font-size: 14px;
}

.collapse-arrow {
  margin-right: 10px;
}

.plus-icon {
  font-size: 25px;
  margin-left: 10px;
  color: var(--primary-color);
  cursor: pointer;
}

.close-icon {
  font-size: 25px;
  margin-left: 5px;
  color: var(--danger-color);
  cursor: pointer;
}

.collapse-top {
  display: flex;
  align-items: center;

  i {
    cursor: pointer;
  }
}

.el-icon-arrow-down,
.el-icon-arrow-right {
  font-weight: bold;
  margin-right: 10px;
}

.collapse-content {
  margin-left: 20px;
  font-size: 13px;
}

.collapse-select {
  margin-left: 10px;
}

.group-span {
  padding: 10px 10px;
  font-size: 14px;
}

.target-label {
  display: inline-block;
  width: 140px;
}

.select-table-body {
  color: var(--text-secondary);
  font-size: 14px;
  margin-bottom: 15px;
}

.select-table-title {
  padding-bottom: 10px;
}
</style>
