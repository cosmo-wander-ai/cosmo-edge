import { t, translateApiMessage } from '@/i18n'

export function reportDeleteResult(message, failures) {
  if (!Array.isArray(failures) || failures.length) {
    message.error(translateApiMessage(failures?.[0]?.resMsg, t('validate.deleteFailed')))
    return false
  }
  message.success(t('common.operationSucceeded'))
  return true
}
