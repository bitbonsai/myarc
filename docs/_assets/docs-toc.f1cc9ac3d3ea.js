(() => {
  const linkSvg = '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M10 13a5 5 0 0 0 7.54.54l3-3a5 5 0 0 0-7.07-7.07l-1.72 1.71"/><path d="M14 11a5 5 0 0 0-7.54-.54l-3 3a5 5 0 0 0 7.07 7.07l1.71-1.71"/></svg>'
  const checkSvg = '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true"><path d="M20 6 9 17l-5-5"/></svg>'
  document.querySelectorAll('.docs-main .post-body :is(h2, h3)[id]').forEach(heading => {
    const id = heading.id
    const anchor = document.createElement('a')
    anchor.className = 'docs-anchor'
    anchor.href = '#' + encodeURIComponent(id)
    anchor.setAttribute('aria-label', 'Copy link to ' + heading.textContent.trim())
    anchor.title = 'Copy link'
    anchor.innerHTML = linkSvg
    let timer = 0
    anchor.addEventListener('click', event => {
      event.preventDefault()
      const url = location.origin + location.pathname + '#' + encodeURIComponent(id)
      history.replaceState(null, '', '#' + encodeURIComponent(id))
      navigator.clipboard?.writeText(url).catch(() => {})
      anchor.classList.add('is-copied')
      anchor.title = 'Copied'
      anchor.innerHTML = checkSvg
      clearTimeout(timer)
      timer = setTimeout(() => {
        anchor.classList.remove('is-copied')
        anchor.title = 'Copy link'
        anchor.innerHTML = linkSvg
      }, 1500)
    })
    heading.appendChild(anchor)
  })

  const links = [...document.querySelectorAll('.docs-toc a[href^="#"]')]
  const headings = links.map(link => document.getElementById(decodeURIComponent(link.hash.slice(1))))
  if (!links.length || headings.some(heading => !heading)) return

  let frame = 0
  // The section in view is the last heading above a line near the top of the window.
  // Once scrolled to the very bottom the last heading wins, since a short final section never reaches that line.
  const update = () => {
    frame = 0
    const line = Math.min(innerHeight * .3, 160)
    let current = 0
    headings.forEach((heading, index) => {
      if (heading.getBoundingClientRect().top <= line) current = index
    })
    if (scrollY > 0 && innerHeight + scrollY >= document.documentElement.scrollHeight - 2) current = headings.length - 1
    links.forEach((link, index) => link.classList.toggle('is-active', index === current))
  }
  const schedule = () => {
    frame ||= requestAnimationFrame(update)
  }
  addEventListener('scroll', schedule, {passive: true})
  addEventListener('resize', schedule)
  update()
})()
