"""Self-contained local benchmark web apps for myArc CLI/MCP evaluation."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import threading


def _catalog_items():
    return [
        {
            'id': f'SKU-{1000 + i}',
            'name': f'Workspace Module {i}',
            'category': ['Core', 'Sync', 'Agent', 'UI'][i % 4],
            'price': round(9.99 + (i * 3.17) % 140, 2),
            'in_stock': i % 5 != 0,
            'notes': f'Deterministic benchmark catalog record #{i} for testing compact outlines and spooling bounds.',
        }
        for i in range(200)
    ]


PAGES = {}


def _build_pages():
    rows = '\n'.join(
        f'<tr data-price="{19 + (i * 17) % 90}" data-stock="{"yes" if i % 3 != 0 else "no"}">'
        f'<td>Plan {i + 1}</td><td>${19 + (i * 17) % 90}</td>'
        f'<td>{"In stock" if i % 3 != 0 else "Backorder"}</td></tr>'
        for i in range(40)
    )
    catalog_json = json.dumps({'total': 200, 'items': _catalog_items()})

    PAGES['/form'] = """<!doctype html>
<html lang="en"><head><meta charset="utf-8"><title>Bench: Form Validation</title></head>
<body>
  <main>
    <h1>Create Workspace Account</h1>
    <form id="f">
      <label>Full name <input id="name" name="name" required></label>
      <label>Work email <input id="email" name="email" type="email" required></label>
      <label>Role
        <select id="role" name="role">
          <option value="dev">Developer</option>
          <option value="design">Designer</option>
          <option value="ops">Operations</option>
        </select>
      </label>
      <label><input id="terms" type="checkbox"> Agree to local-only terms</label>
      <button type="submit">Create account</button>
    </form>
    <p id="status" role="status"></p>
  </main>
  <script>
    document.getElementById('f').addEventListener('submit', (e) => {
      e.preventDefault();
      const name = document.getElementById('name').value.trim();
      const email = document.getElementById('email').value.trim();
      const role = document.getElementById('role').value;
      const terms = document.getElementById('terms').checked;
      const status = document.getElementById('status');
      if (!name || !email.includes('@') || !terms) {
        status.textContent = 'Validation failed';
        return;
      }
      status.textContent = `Account ready for ${name} (${role})`;
    });
  </script>
</body></html>"""

    PAGES['/table'] = f"""<!doctype html>
<html lang="en"><head><meta charset="utf-8"><title>Bench: Sortable Table</title></head>
<body>
  <main>
    <h1>Hardware Plans</h1>
    <label>Filter <input id="q" placeholder="Search plans"></label>
    <button id="sort-asc" type="button">Sort price ascending</button>
    <table>
      <thead><tr><th>Plan</th><th>Price</th><th>Availability</th></tr></thead>
      <tbody id="body">{rows}</tbody>
    </table>
    <p id="summary"></p>
  </main>
  <script>
    const body = document.getElementById('body');
    const summary = document.getElementById('summary');
    document.getElementById('sort-asc').addEventListener('click', () => {{
      const trs = Array.from(body.querySelectorAll('tr'));
      trs.sort((a, b) => Number(a.dataset.price) - Number(b.dataset.price));
      trs.forEach(tr => body.appendChild(tr));
      summary.textContent = 'Cheapest: ' + trs[0].children[0].textContent + ' ' + trs[0].children[1].textContent;
    }});
  </script>
</body></html>"""

    PAGES['/modal'] = """<!doctype html>
<html lang="en"><head><meta charset="utf-8"><title>Bench: Modal Flow</title></head>
<body>
  <main>
    <h1>Project Danger Zone</h1>
    <p id="state">Status: active</p>
    <button id="open-modal" type="button">Archive project</button>
    <dialog id="dlg">
      <h2>Confirm archive</h2>
      <label>Type ARCHIVE <input id="confirm-input"></label>
      <button id="confirm-btn" type="button">Confirm archive</button>
      <button id="cancel-btn" type="button">Cancel</button>
    </dialog>
  </main>
  <script>
    const dlg = document.getElementById('dlg');
    document.getElementById('open-modal').addEventListener('click', () => dlg.showModal());
    document.getElementById('cancel-btn').addEventListener('click', () => dlg.close());
    document.getElementById('confirm-btn').addEventListener('click', () => {
      if (document.getElementById('confirm-input').value === 'ARCHIVE') {
        document.getElementById('state').textContent = 'Status: archived';
        dlg.close();
      }
    });
  </script>
</body></html>"""

    PAGES['/debug'] = """<!doctype html>
<html lang="en"><head><meta charset="utf-8"><title>Bench: Console & Network Debug</title></head>
<body>
  <main>
    <h1>Checkout Diagnostics</h1>
    <p>Triggers a warning, a console error, an uncaught TypeError, and two failing API calls.</p>
  </main>
  <script>
    console.warn('deprecated_currency_format');
    console.error('PAYMENT_TIMEOUT: gateway 504');
    fetch('/api/404?session=local-bench');
    fetch('/api/500');
    setTimeout(() => { throw new TypeError('cannot read property receipt of undefined'); }, 40);
  </script>
</body></html>"""

    PAGES['/responsive'] = """<!doctype html>
<html lang="en"><head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>Bench: Responsive Viewport</title>
  <style>
    .mobile-banner { display: none; }
    @media (max-width: 600px) {
      .mobile-banner { display: block; }
      .desktop-banner { display: none; }
    }
  </style>
</head>
<body>
  <main>
    <h1 id="dims">Viewport</h1>
    <p class="mobile-banner">MOBILE_NAV_VISIBLE</p>
    <p class="desktop-banner">DESKTOP_NAV_VISIBLE</p>
  </main>
  <script>
    const update = () => {
      document.getElementById('dims').textContent = `${window.innerWidth}x${window.innerHeight}`;
    };
    window.addEventListener('resize', update);
    update();
  </script>
</body></html>"""

    PAGES['/catalog'] = f"""<!doctype html>
<html lang="en"><head><meta charset="utf-8"><title>Bench: Large Catalog</title></head>
<body><pre id="payload">{catalog_json}</pre></body></html>"""


_build_pages()


class BenchHandler(BaseHTTPRequestHandler):
    def do_GET(self):
        path = self.path.split('?', 1)[0]
        if path == '/api/404':
            self.send_response(404)
            self.send_header('Content-Type', 'application/json')
            self.end_headers()
            self.wfile.write(b'{"error":"not_found"}')
            return
        if path == '/api/500':
            self.send_response(500)
            self.send_header('Content-Type', 'application/json')
            self.end_headers()
            self.wfile.write(b'{"error":"upstream_timeout"}')
            return
        body = PAGES.get(path)
        if body is None:
            self.send_response(404)
            self.end_headers()
            return
        encoded = body.encode('utf-8')
        self.send_response(200)
        self.send_header('Content-Type', 'text/html; charset=utf-8')
        self.send_header('Content-Length', str(len(encoded)))
        self.end_headers()
        self.wfile.write(encoded)

    def log_message(self, format, *args):
        pass


def start_server(port=0):
    server = ThreadingHTTPServer(('127.0.0.1', port), BenchHandler)
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    return server, server.server_address[1]
