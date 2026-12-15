<template>
  <el-dialog class="dialogtype ui-admin-dialog" v-if="visible" :model-value="visible" @close="handleClose" width="560px" center>
    <div>
      <el-form class="form-wrap" :model="form" ref="formRef" :label-width="currentLocale === 'en-US' ? '160px' : '125px'">
        <el-form-item prop="photo" :label="t('basePic.photo')" :rules="{ type: 'array', required: true, message: t('basePic.photoRequired') }">
          <Upload :fileList="form.photo" :limit="5" @click="onProgress" @delete="releasePreview" />
        </el-form-item>
      </el-form>
      <span style="font-size: 12px; color: var(--text-secondary); margin-left: 125px;">{{ t('basePic.photoSizeTip') }}</span>

      <div class="obsBtoon">
        <el-button @click="handleClose" size="small">{{ t('action.cancel') }}</el-button>
        <el-button @click="submitForm" type="primary" size="small">{{ t('action.save') }}</el-button>
      </div>
    </div>
  </el-dialog>
</template>

<script setup>
import { ref, reactive, getCurrentInstance } from 'vue'
import Upload from '../../components/Upload.vue'
import { t, currentLocale } from '@/i18n'
import { uploadFileInChunks, UploadPurpose } from '@/utils/chunkUpload'

const props = defineProps({
  visible: Boolean,
  thingsLibId: [String, Number]
})
const emit = defineEmits(['update:visible', 'updateLib'])
const { proxy } = getCurrentInstance()
const formRef = ref(null)
const form = reactive({ photo: [] })

function handleClose() {
  form.photo.forEach(releasePreview)
  form.photo = []
  emit('update:visible', false)
}

function onProgress(file, index) {
  const supportedTypes = new Set(['image/jpeg', 'image/png', 'image/bmp'])
  if (!file || !supportedTypes.has(file.type)) {
    return proxy.$message.error(t('basePic.photoFormatError'))
  }
  if (!Number.isSafeInteger(file.size) || file.size <= 0) {
    return proxy.$message.error(t('api.error.UpLoadDataEmpty'))
  }

  const entry = {
    rawFile: file,
    previewUrl: URL.createObjectURL(file),
    pictureName: ''
  }
  if (index || index === 0) {
    releasePreview(form.photo[index])
    form.photo[index] = entry
  } else {
    form.photo.push(entry)
  }
  formRef.value.clearValidate('photo')
}

function releasePreview(entry) {
  if (entry?.previewUrl) URL.revokeObjectURL(entry.previewUrl)
}

async function submitForm() {
  try {
    await formRef.value.validate()
  } catch (_) {
    return
  }

  const thingsLibId = props.thingsLibId
  const stagedUploads = []
  try {
    const thingsList = []
    for (const entry of form.photo) {
      const staged = await uploadFileInChunks(entry.rawFile, {
        purpose: UploadPurpose.IMAGE,
        uploadChunk: formData => proxy.$API.uploadAtomicModelTemp(formData),
        cancelUpload: data => proxy.$API.cancelAtomicModelUpload(data),
        getCapabilities: () => proxy.$API.getUploadCapabilities()
      })
      stagedUploads.push(staged)
      thingsList.push({
        pictureUploadId: staged.uploadId,
        pictureName: entry.pictureName || ''
      })
    }

    await proxy.$API.addLibThings({
      thingsOperation: 1,
      thingsLibId,
      thingsList
    })
    handleClose()
    emit('updateLib')
    proxy.$message.success(t('common.operationSucceeded'))
  } catch (error) {
    await Promise.allSettled(stagedUploads.map(upload =>
      proxy.$API.cancelAtomicModelUpload({ uploadId: upload.uploadId })
    ))
    throw error
  }
}
</script>

<style scoped lang="scss">
.form-wrap {
  padding: 0 30px 0 10px;
}
.obsBtoon {
  text-align: center;
  margin-top: 30px;
  .el-button + .el-button {
    margin-left: 20px;
  }
}
</style>
