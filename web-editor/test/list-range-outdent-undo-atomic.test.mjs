// SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
// SPDX-License-Identifier: GPL-3.0-or-later

import assert from 'node:assert/strict'
import test from 'node:test'
import { Window } from 'happy-dom'
import { Editor } from '@tiptap/core'
import { createTiptapExtensions } from '../src/runtime/tiptap-extensions.js'

function setupDom() {
    const window = new Window()
    for (const [name, value] of Object.entries({
        window,
        document: window.document,
        navigator: window.navigator,
        Node: window.Node,
        Element: window.Element,
        HTMLElement: window.HTMLElement,
        DocumentFragment: window.DocumentFragment,
        Event: window.Event,
        KeyboardEvent: window.KeyboardEvent,
        CustomEvent: window.CustomEvent,
        MutationObserver: window.MutationObserver,
        getComputedStyle: window.getComputedStyle.bind(window),
        requestAnimationFrame: (cb) => setTimeout(cb, 0),
        cancelAnimationFrame: clearTimeout,
    })) {
        Object.defineProperty(globalThis, name, { value, writable: true, configurable: true })
    }
    return window
}

function createEditor(window, content) {
    const element = window.document.createElement('div')
    window.document.body.appendChild(element)
    return new Editor({ element, extensions: createTiptapExtensions(), content })
}

function text(t) {
    return { type: 'text', text: t }
}

function paragraph(value) {
    return { type: 'paragraph', content: value ? [text(value)] : [] }
}

function taskItem(value, checked = false, content = []) {
    return {
        type: 'taskItem',
        attrs: { checked, dvnIndentLevel: 0 },
        content: [paragraph(value), ...content],
    }
}

function listItem(value, indent = 0, content = []) {
    return {
        type: 'listItem',
        attrs: { dvnIndentLevel: indent },
        content: [paragraph(value), ...content],
    }
}

function list(type, content, attrs = {}) {
    return { type, attrs, content }
}

function findTextblock(editor, value, occurrence = 0) {
    const matches = []
    editor.state.doc.descendants((node, pos) => {
        if ((node.type.name === 'paragraph' || node.type.name === 'heading') && node.textContent === value) {
            matches.push({ node, pos })
        }
        return true
    })
    assert.ok(matches[occurrence], `missing textblock ${value}#${occurrence}`)
    return matches[occurrence]
}

function selectRange(editor, fromText, toText, toOccurrence = 0) {
    const first = findTextblock(editor, fromText)
    const last = findTextblock(editor, toText, toOccurrence)
    editor.chain().focus().setTextSelection({
        from: first.pos + 1,
        to: last.pos + 1 + last.node.content.size,
    }).run()
}

function shiftTab(editor, window) {
    editor.isFocused = true
    const event = new window.KeyboardEvent('keydown', {
        key: 'Tab',
        bubbles: true,
        cancelable: true,
        shiftKey: true,
    })
    editor.view.dom.dispatchEvent(event)
    return event
}

function assertOneUndoRestores(editor, label) {
    const before = JSON.stringify(editor.getJSON())
    shiftTab(editor, globalThis.window)
    const after = JSON.stringify(editor.getJSON())
    assert.notEqual(after, before, `${label}: Shift+Tab must change the document`)
    assert.equal(editor.commands.undo(), true, `${label}: undo should be available`)
    assert.equal(JSON.stringify(editor.getJSON()), before, `${label}: one Undo must restore the exact pre-action document`)
    assert.equal(editor.commands.redo(), true, `${label}: redo should be available`)
    assert.equal(JSON.stringify(editor.getJSON()), after, `${label}: one Redo must restore the exact post-action document`)
}

test('DVN-BUG-007: cross-type range outdent is one Undo step', () => {
    const window = setupDom()
    const editor = createEditor(window, {
        type: 'doc',
        content: [list('taskList', [
            taskItem('撤销交叉根', false, [list('orderedList', [
                listItem('撤销有序子1', 0, [list('bulletList', [listItem('撤销无序孙1')])]),
                listItem('撤销有序子2'),
            ], { start: 1 })]),
            taskItem('撤销交叉尾'),
        ])],
    })
    selectRange(editor, '撤销交叉根', '撤销有序子1')
    assertOneUndoRestores(editor, 'crossMixed')
    editor.destroy()
})

test('DVN-BUG-007: flat visual range outdent is one Undo step', () => {
    const window = setupDom()
    const editor = createEditor(window, {
        type: 'doc',
        content: [list('bulletList', [
            listItem('撤回扁平A', 0),
            listItem('撤回扁平B', 1),
            listItem('撤回扁平C', 2),
            listItem('撤回扁平D', 2),
            listItem('撤回扁平E', 0, [list('bulletList', [listItem('撤回扁平E子')])]),
        ])],
    })
    editor.commands.selectAll()
    assertOneUndoRestores(editor, 'flatVisual')
    editor.destroy()
})
