import moment from 'moment'

export const formatEventTime = value => value ? moment(value).format('YYYY-MM-DD HH:mm:ss') : ''

export function eventProperty(value) {
  if (!value) return {}
  try {
    return (typeof value === 'string' ? JSON.parse(value) : value) || {}
  } catch {
    return {}
  }
}

export const hasFields = value => !!value && Object.keys(value).length > 0

const vehicleDictionaries = {
  orientation: 'vehicleorientation',
  vehicleColor: 'vehiclecolor',
  vehicleClass: 'vehicleclass',
  plateColor: 'vehicleplatecolor'
}

export function vehicleField(property, key, dictionaries) {
  if (key === 'inAreaTime' || key === 'outAreaTime') {
    return formatEventTime(Number(property.target?.[key]))
  }
  const value = property.vehicle?.[key]
  if (key === 'plate') return value || ''
  return dictionaries[vehicleDictionaries[key]]?.find(item => item.value === value)?.label || ''
}
