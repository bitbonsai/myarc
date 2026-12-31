(() => {
  const trigger = document.querySelector('.fireworks-trigger')
  if (!trigger) return
  const button = trigger.querySelector('.fireworks-btn')
  const canvas = document.createElement('canvas')
  canvas.className = 'fireworks-canvas'
  canvas.setAttribute('aria-hidden', 'true')
  document.body.appendChild(canvas)

  const ctx = canvas.getContext('2d')
  const reduced = matchMedia('(prefers-reduced-motion: reduce)').matches
  const palettes = [
    ['#ffd166', '#fff3c4', '#f4a261'],
    ['#e63946', '#ff8fa3', '#fff0f3'],
    ['#60a5fa', '#bae6fd', '#f8fafc'],
    ['#f59e0b', '#fde68a', '#ffffff'],
    ['#c084fc', '#f5d0fe', '#ffffff'],
    ['#fb7185', '#fda4af', '#fef08a']
  ]

  let width = 0
  let height = 0
  let dpr = 1
  let raf = 0
  let last = 0
  const rockets = []
  const sparks = []

  const resize = () => {
    dpr = Math.min(window.devicePixelRatio || 1, 2)
    width = window.innerWidth
    height = window.innerHeight
    canvas.width = Math.round(width * dpr)
    canvas.height = Math.round(height * dpr)
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0)
  }

  const rand = (min, max) => min + Math.random() * (max - min)
  const pick = list => list[Math.floor(Math.random() * list.length)]

  const explode = (x, y, palette) => {
    const style = Math.random()
    const count = style < 0.25 ? 84 : 68
    const willow = style >= 0.72
    const ring = style < 0.25
    for (let i = 0; i < count; i++) {
      const angle = ring ? (Math.PI * 2 * i) / count + rand(-0.04, 0.04) : Math.random() * Math.PI * 2
      const speed = ring ? rand(3.6, 4.4) : willow ? rand(1.4, 4.8) : Math.pow(Math.random(), 0.55) * 5.8 + 0.8
      sparks.push({
        x,
        y,
        px: x,
        py: y,
        vx: Math.cos(angle) * speed,
        vy: Math.sin(angle) * speed - (willow ? 0.6 : 0.3),
        drag: willow ? 0.968 : 0.952,
        gravity: willow ? 0.085 : 0.062,
        life: 0,
        ttl: willow ? rand(1.35, 2.0) : rand(0.9, 1.55),
        size: willow ? rand(1.5, 2.4) : rand(1.4, 2.6),
        color: pick(palette),
        twinkle: Math.random() < 0.45
      })
    }
    for (let i = 0; i < 18; i++) {
      const angle = Math.random() * Math.PI * 2
      const speed = rand(0.5, 2.2)
      sparks.push({
        x,
        y,
        px: x,
        py: y,
        vx: Math.cos(angle) * speed,
        vy: Math.sin(angle) * speed,
        drag: 0.93,
        gravity: 0.03,
        life: 0,
        ttl: rand(0.35, 0.65),
        size: rand(1.2, 2.0),
        color: '#ffffff',
        twinkle: true
      })
    }
  }

  const launch = (xRatio, delay) => {
    setTimeout(() => {
      const x = width * (xRatio ?? rand(0.16, 0.84))
      const targetY = height * rand(0.16, 0.44)
      const palette = pick(palettes)
      rockets.push({
        x,
        y: height + 10,
        px: x,
        py: height + 10,
        vx: rand(-1.1, 1.1),
        vy: -Math.sqrt(2 * 0.24 * (height - targetY)) * rand(0.95, 1.05),
        targetY,
        palette
      })
      start()
    }, delay)
  }

  const salvo = count => {
    if (!width) resize()
    for (let i = 0; i < count; i++) {
      const slot = (i + 0.5) / count
      launch(Math.min(0.88, Math.max(0.12, slot + rand(-0.08, 0.08))), i * rand(170, 290))
    }
  }

  const tick = now => {
    const dt = Math.min(0.05, (now - last) / 1000 || 0.016)
    const step = dt * 60
    last = now

    ctx.globalCompositeOperation = 'destination-out'
    ctx.fillStyle = 'rgba(0, 0, 0, 0.16)'
    ctx.fillRect(0, 0, width, height)

    ctx.globalCompositeOperation = 'lighter'

    for (let i = rockets.length - 1; i >= 0; i--) {
      const r = rockets[i]
      r.px = r.x
      r.py = r.y
      r.x += r.vx * step
      r.y += r.vy * step
      r.vy += 0.24 * step

      ctx.strokeStyle = 'rgba(255, 232, 178, 0.85)'
      ctx.lineWidth = 2.2
      ctx.lineCap = 'round'
      ctx.beginPath()
      ctx.moveTo(r.px, r.py)
      ctx.lineTo(r.x, r.y)
      ctx.stroke()

      if (Math.random() < 0.7) {
        sparks.push({
          x: r.x,
          y: r.y,
          px: r.x,
          py: r.y,
          vx: rand(-0.5, 0.5),
          vy: rand(0.4, 1.4),
          drag: 0.94,
          gravity: 0.04,
          life: 0,
          ttl: rand(0.18, 0.34),
          size: rand(1.0, 1.6),
          color: '#fde68a',
          twinkle: false
        })
      }

      if (r.vy >= -0.6 || r.y <= r.targetY) {
        explode(r.x, r.y, r.palette)
        rockets.splice(i, 1)
      }
    }

    for (let i = sparks.length - 1; i >= 0; i--) {
      const s = sparks[i]
      s.life += dt
      if (s.life >= s.ttl) {
        sparks.splice(i, 1)
        continue
      }
      s.px = s.x
      s.py = s.y
      const drag = Math.pow(s.drag, step)
      s.vx *= drag
      s.vy = s.vy * drag + s.gravity * step
      s.x += s.vx * step
      s.y += s.vy * step

      const progress = s.life / s.ttl
      let alpha = 1 - progress * progress
      if (s.twinkle && progress > 0.45 && Math.sin(s.life * 48) < 0) alpha *= 0.25

      ctx.globalAlpha = Math.max(0, alpha)
      ctx.strokeStyle = s.color
      ctx.lineWidth = s.size * (1 - progress * 0.45)
      ctx.lineCap = 'round'
      ctx.beginPath()
      ctx.moveTo(s.px, s.py)
      ctx.lineTo(s.x, s.y)
      ctx.stroke()
    }
    ctx.globalAlpha = 1

    if (rockets.length || sparks.length) {
      raf = requestAnimationFrame(tick)
    } else {
      ctx.clearRect(0, 0, width, height)
      raf = 0
    }
  }

  const start = () => {
    if (raf) return
    last = performance.now()
    raf = requestAnimationFrame(tick)
  }

  resize()
  window.addEventListener('resize', resize, { passive: true })

  if (button) button.addEventListener('click', () => salvo(5))

  if (!reduced && 'IntersectionObserver' in window) {
    let fired = false
    const observer = new IntersectionObserver(entries => {
      if (fired || !entries.some(e => e.isIntersecting)) return
      fired = true
      observer.disconnect()
      salvo(6)
    }, { threshold: 0.4 })
    observer.observe(trigger)
  }
})()
