import { useLayoutEffect, useRef, useState } from 'react'
import type { ReactNode } from 'react'
import { createPortal } from 'react-dom'
import './SynthToolbarLayout.css'

const HOST_ID = 'snt-shared-synth-toolbar-actions'

export function SynthToolbarRow({ children }: { children: ReactNode }) {
  return <div className="snt-synth-toolbar-row">
    <div className="snt-synth-toolbar-tabs">{children}</div>
    <div id={HOST_ID} className="snt-synth-toolbar-host" />
  </div>
}

/** Only the existing action markup is portaled. All callbacks and synth state
 * remain owned by their original editor. A hidden, mounted editor must not
 * expose its actions in the shared header. */
export function SynthToolbarActions({ children }: { children: ReactNode }) {
  const anchor = useRef<HTMLSpanElement>(null)
  const [target, setTarget] = useState<HTMLElement | null>(null)
  const [visible, setVisible] = useState(false)
  useLayoutEffect(() => {
    const node = anchor.current
    if (!node) return
    const sync = () => {
      const host = document.getElementById(HOST_ID)
      setTarget(host)
      setVisible(node.getClientRects().length > 0 && getComputedStyle(node).visibility !== 'hidden')
    }
    sync()
    const observer = new MutationObserver(sync)
    // Observe workspace/tab visibility, not the frequently changing synth DOM.
    for (let parent: HTMLElement | null = node; parent; parent = parent.parentElement) {
      observer.observe(parent, { attributes: true, attributeFilter: ['class', 'style', 'hidden'] })
    }
    const resize = new ResizeObserver(sync)
    resize.observe(node)
    window.addEventListener('resize', sync)
    return () => {
      observer.disconnect()
      resize.disconnect()
      window.removeEventListener('resize', sync)
    }
  }, [])
  return <>
    <span ref={anchor} className="snt-synth-toolbar-anchor" aria-hidden="true" />
    {target ? createPortal(<div className={`snt-synth-toolbar-actions${anchor.current?.closest('.sw-root') ? ' sw-root' : ''}`} hidden={!visible}>{children}</div>, target) : children}
  </>
}
