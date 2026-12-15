<template>
  <el-dialog class="dialogtype ui-admin-dialog" v-if="visible" :model-value="visible" @close="handleClose" width="560px" center>
    <div>
      <el-form class="form-wrap" :model="form" ref="formRef" :label-width="currentLocale === 'en-US' ? '130px' : '100px'">
        <el-form-item prop="photo" :label="t('basePic.photo')" :rules="{ type: 'array', required: true, message: t('basePic.photoRequired') }">
          <Upload :fileList="form.photo" :limit="5" @click="onProgress" />
        </el-form-item>
      </el-form>
      <div style="margin-left: 100px;">
        <span style="font-size: 12px; color: var(--text-secondary);">{{ t('basePic.workClothesPhotoTip') }}</span>
      </div>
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
  personLibId: [String, Number]
})
const emit = defineEmits(['update:visible', 'updateLib'])
const { proxy } = getCurrentInstance()
const formRef = ref(null)
const form = reactive({ photo: [] })

function handleClose() {
  form.photo = []
  emit('update:visible', false)
}

async function onProgress(file, index) {
  const supportedTypes = new Set(['image/jpeg', 'image/png', 'image/bmp'])
  if (!file || !supportedTypes.has(file.type)) {
    return proxy.$message.error(t('basePic.photoFormatError'))
  }
  if (!Number.isSafeInteger(file.size) || file.size <= 0) {
    return proxy.$message.error(t('api.error.UpLoadDataEmpty'))
  }

  const photos = form.photo
  let stagedUpload
  try {
    stagedUpload = await uploadFileInChunks(file, {
      purpose: UploadPurpose.IMAGE,
      uploadChunk: formData => proxy.$API.uploadAtomicModelTemp(formData),
      cancelUpload: data => proxy.$API.cancelAtomicModelUpload(data),
      getCapabilities: () => proxy.$API.getUploadCapabilities()
    })
    const res = await proxy.$API.detectPerson({ uploadId: stagedUpload.uploadId })
    if (photos !== form.photo) return
    const item = {
      pictureUrl: res.resData.pictureUrl,
      pictureName: ''
    }
    if (index || index === 0) {
      photos[index] = item
    } else {
      photos.push(item)
    }
    formRef.value?.clearValidate('photo')
  } catch (error) {
    if (stagedUpload?.uploadId) {
      await proxy.$API.cancelAtomicModelUpload({
        uploadId: stagedUpload.uploadId
      }).catch(() => {})
    }
    throw error
  }
}

async function submitForm() {
  try {
    await formRef.value.validate()
  } catch (_) {
    return
  }

  await proxy.$API.addLibPerson({
    personOperation: 1,
    personLibId: props.personLibId,
    personList: form.photo
  })
  handleClose()
  emit('updateLib')
  proxy.$message.success(t('common.operationSucceeded'))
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
