import { t } from '@/i18n'
import { eventProperty } from '../eventQuery/eventDisplay'

export const diagnosisId = '980010'
const reasons = new Set(['idle', 'waiting', 'unknown', 'progressing', 'no_finding',
  'no_video_packets', 'decode_stalled', 'sample_missing', 'black', 'white', 'suspected_freeze',
  'underexposed', 'overexposed', 'obstruction', 'blur'])
const phases = new Set(['raised', 'recovered', 'ended', 'superseded'])

export const healthText = name => reasons.has(name) || phases.has(name)
  ? t('videoHealth.' + name) : '—'

export function diagnosisEvent(row) {
  const event = eventProperty(row?.property).videoHealth
  return phases.has(event?.phase) && reasons.has(event.reason) ? event : null
}

export const ratio = value => Number.isFinite(value) && value >= 0 ? Math.round(value * 100) + '%' : '—'

export const durationText = event => event.phase === 'raised' ? '—'
  : t('videoHealth.seconds', { n: Math.round(event.durationMs / 100) / 10 })

export function summaryText(row) {
  const event = diagnosisEvent(row)
  if (!event) return ''
  const parts = [healthText(event.reason), healthText(event.phase)]
  if (event.phase !== 'raised') parts.push(durationText(event))
  return parts.join(' · ')
}
