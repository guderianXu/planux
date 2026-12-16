// Loaded only by the Electron main process. Never expose a generic command API.
import { app, Menu, BrowserWindow } from 'electron';
import { createConnection } from 'node:net';
import { existsSync } from 'node:fs';

const { XDG_RUNTIME_DIR: runtime, WAYLAND_DISPLAY: display } = process.env;
if (runtime && display && !display.includes('/') && process.env.PLANUX_DESKTOP?.startsWith('plaos')) {
    const path = runtime + '/placode-menu-' + display;
    if (existsSync(path)) {
        process.env.PLANUX_PLACODE_APP_MENU = "1";
        connectDesktop(path);
    }
}

function connectDesktop(path) {
    const socket = createConnection(path);
    let revision = 0;
    let target;
    let timer;
    let commands = new Map();
    const hidden = new Set();
    const trace = (...args) => { if (process.env.PLANUX_MENU_TRACE) console.info('PlaCode menu', ...args); };

    function refresh() {
        clearTimeout(timer);
        timer = setTimeout(send, 60);
    }

    function send() {
        const win = BrowserWindow.getFocusedWindow();
        const menu = win?.getMenu?.() ?? Menu.getApplicationMenu();
        if (!socket.writable || !win || !menu?.items.length || win.isDestroyed()) return;
        target = win;
        commands = new Map();
        let next = 0;
        function convert(item) {
            const id = ++next;
            const children = item.submenu?.items.filter(i => i.visible).map(convert) ?? [];
            const label = item.label.replace(/\(&.\)/g, '').replace(/&&|&/g, m => m === '&&' ? '&' : '').replaceAll('_', '__');
            const row = { id, label, children, hasChildren: children.length > 0, visible: item.visible,
                enabled: item.enabled, separator: item.type === 'separator' };
            if (item.type === 'checkbox' || item.type === 'radio') {
                row['toggle-type'] = item.type === 'radio' ? 'radio' : 'checkmark';
                row['toggle-state'] = Number(item.checked);
            }
            if (!item.submenu && !row.separator) {
                if (item.accelerator) row.label += '    ' + item.accelerator.replace(/CommandOrControl|CmdOrCtrl/g, 'Ctrl');
                commands.set(id, () => {
                    if (item.enabled && item.visible) item.click({ triggeredByAccelerator: false }, win, win.webContents);
                });
            }
            return row;
        }
        const rows = menu.items.filter(i => i.visible).map(convert);
        if (!rows.length || !rows.every(r => r.hasChildren)) return;
        const close = ++next, quit = ++next;
        commands.set(close, () => win.close());
        commands.set(quit, () => app.quit());
        const action = (id,label) => ({id,label,enabled:true,visible:true,hasChildren:false,children:[]});
        rows.unshift({id:++next,label:'PlaCode',enabled:true,visible:true,hasChildren:true,
            children:[action(close,'关闭窗口'),action(quit,'退出 PlaCode')]});
        socket.write(JSON.stringify({revision:++revision,rows}) + '\n');
        trace('sent',revision,win.id,rows.map(r => r.label).join('|'),commands.size);
    }

    function receive(line) {
        if (line === 'refresh') return refresh();
        const [op, serial, id] = line.split(' ');
        if (+serial !== revision || !target || target.isDestroyed() || !target.isFocused()) return;
        if (op === 'shown') {
            if (target.isMenuBarVisible()) {
                hidden.add(target);
                target.setMenuBarVisibility(false);
            }
            trace('shown',target.id,target.isMenuBarVisible());
        } else if (op === 'click') {
            trace('click',id);
            try { commands.get(+id)?.(); } catch (error) { console.error("PlaCode menu action failed", error); }
            refresh();
        }
    }

    const install = Menu.setApplicationMenu;
    Menu.setApplicationMenu = function(menu) {
        const result = install.call(this, menu);
        if (menu) refresh();
        return result;
    };
    app.on('browser-window-focus', refresh);
    app.on('browser-window-created', (_, win) => win.once('closed', () => hidden.delete(win)));
    let buffer = '';
    socket.setEncoding('utf8');
    socket.on('connect', refresh);
    socket.on('data', chunk => {
        const lines = (buffer + chunk).split('\n');
        buffer = lines.pop();
        for (const line of lines) receive(line);
    });
    socket.on('error', err => trace(err.message));
    socket.on('close', () => {
        clearTimeout(timer);
        app.off('browser-window-focus', refresh);
        Menu.setApplicationMenu = install;
        for (const win of hidden) if (!win.isDestroyed()) win.setMenuBarVisibility(true);
        hidden.clear();
    });
}
