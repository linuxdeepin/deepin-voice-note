// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
// SPDX-License-Identifier: GPL-3.0-or-later

function isSpaceKey(event) {
  return event.code === 'Space'
    || event.keyCode === 32
    || event.key === ' '
    || event.key === 'Spacebar'
}

// Space belongs to playback only when focus is inside the voice block. Ordinary
// editor text keeps native Space input. Repeated keydowns from a held key are
// consumed inside the playback scope, but perform no toggle: otherwise
// ProseMirror sees the Space and replaces the selected voice node with text.
export function installVoicePlaybackSpaceShortcut(editor, targetDocument = document) {
  const onKeyDown = (event) => {
    if (event.ctrlKey || event.metaKey || event.altKey || !isSpaceKey(event)) return
    if (window.__dvnTiptapVoicePlaybackEnabled === false) return
    const target = event.target
    if (!(target instanceof Node) || !editor.view.dom.contains(target)) return
    const element = target instanceof Element ? target : target.parentElement
    const targetVoiceBox = element?.closest('.voiceInfoBox[data-type="voice-block"]')
    const selectedNode = editor.state?.selection?.node
    const voiceNodeSelected = selectedNode?.type?.name === 'voiceBlock'
    if (!targetVoiceBox && !voiceNodeSelected) return

    // Consume every Space in the playback scope, including repeats. A repeated
    // keydown must not reach ProseMirror or it can replace/delete the selected
    // voice node even though the playback toggle itself is ignored.
    event.preventDefault()
    event.stopPropagation()
    if (event.repeat) return

    const scope = targetVoiceBox || targetDocument
    const playback = scope.querySelector('.voicePlayback.play, .voicePlayback.pause')
    const button = playback?.querySelector('.voiceBtn')
    if (!button) return
    button.click()
  }
  targetDocument.addEventListener('keydown', onKeyDown, true)
  return () => targetDocument.removeEventListener('keydown', onKeyDown, true)
}
