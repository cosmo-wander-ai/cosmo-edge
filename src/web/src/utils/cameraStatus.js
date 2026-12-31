import { t } from '@/i18n'

const reasonKeys = {
  connection_failed: 'cameraDiagnostics.connectionFailed',
  connection_refused: 'cameraDiagnostics.connectionRefused',
  connection_timeout: 'cameraDiagnostics.connectionTimeout',
  network_unreachable: 'cameraDiagnostics.networkUnreachable',
  invalid_url: 'cameraDiagnostics.invalidUrl',
  unsupported_host: 'cameraDiagnostics.unsupportedHost',
  device_unavailable: 'cameraDiagnostics.deviceUnavailable',
  file_not_found: 'cameraDiagnostics.fileNotFound',
  authentication_failed: 'cameraDiagnostics.authenticationFailed',
  rtsp_server_error: 'api.error.RtspServerError',
  stream_open_failed: 'cameraDiagnostics.streamOpenFailed',
  stream_read_failed: 'cameraDiagnostics.streamReadFailed',
  resolution_unsupported: 'status.unsupportedResolution'
}

// A newly saved ONVIF endpoint can answer a TCP probe before a single RTSP
// session has opened. A successful capture or preview supplies cached dimensions.
export const isOnvifStreamPending = channel =>
  Number(channel?.channelType) === 2 && Number(channel?.channelStatus) === 1 &&
  !(Number(channel.width) > 0 && Number(channel.height) > 0)

export const cameraStatusReason = channel => {
  if (Number(channel?.channelStatus) === 1) return ''
  const key = reasonKeys[channel?.statusReason]
  return key ? t(key) : ''
}
