import { downloadZip } from 'client-zip'

export function selectedMediaFiles(rows, selectedIds, kind) {
  const selected = new Set(selectedIds)
  const files = []
  for (const [index, row] of rows.entries()) {
    if (!selected.has(row.id)) continue
    const id = String(row.id).replace(/[^\p{L}\p{N}_-]/gu, '_').slice(0, 80)
    const folder = `${index + 1}_${id}`
    const add = (value, name, type) => {
      if (typeof value === 'string' && value.trim()) {
        files.push({ url: value.trim(), name: `${folder}/${name}`, type })
      }
    }
    if (kind !== 'videos') {
      add(row.fullPicture, 'full', 'image')
      if (row.detectedPicture !== row.fullPicture) add(row.detectedPicture, 'capture', 'image')
    }
    if (kind !== 'images') add(row.video, 'video', 'video')
  }
  return files
}

function mediaExtension(file, mime) {
  const known = file.type === 'image' ? ['jpeg', 'jpg', 'png', 'webp'] : ['mp4', 'webm']
  const subtype = mime.split('/')[1]
  if (known.includes(subtype)) return subtype === 'jpeg' ? 'jpg' : subtype
  const suffix = file.url.split(/[?#]/)[0].split('.').pop().toLowerCase()
  return known.includes(suffix) ? suffix : (file.type === 'image' ? 'jpg' : 'mp4')
}

export async function buildMediaArchive(files, signal, onProgress) {
  let saved = 0
  let failed = 0
  async function* entries() {
    for (const file of files) {
      let blob
      try {
        const response = await fetch(file.url, { signal })
        const mime = (response.headers.get('Content-Type') || '').split(';')[0].trim().toLowerCase()
        if (!response.ok || (mime && mime !== 'application/octet-stream' && !mime.startsWith(file.type + '/'))) {
          throw new Error('Media unavailable')
        }
        blob = await response.blob()
        if (!blob.size) throw new Error('Empty media')
      } catch (error) {
        if (signal.aborted) throw error
        failed++
        onProgress(saved + failed)
        continue
      }
      yield { name: file.name + '.' + mediaExtension(file, blob.type.split(';')[0]), input: blob }
      saved++
      onProgress(saved + failed)
    }
  }
  const archive = await downloadZip(entries()).blob()
  return { archive: saved ? archive : null, saved, failed }
}
