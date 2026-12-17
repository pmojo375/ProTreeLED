// One open tip at a time. The description stays attached to the control
// for screen readers even while its visual popup is hidden.
let current, pinned, timer;
export function closeHelp() {
  clearTimeout(timer);
  if (current) {
    current.tip.hidden = true;
    current.button.setAttribute('aria-expanded', 'false');
  }
  current = pinned = null;
}

export function helpButton(input, name, text, detail = '') {
  const button = document.createElement('button');
  button.type = 'button';
  button.className = 'help';
  button.textContent = '?';
  button.setAttribute('aria-label', 'Help for ' + name);
  button.setAttribute('aria-expanded', 'false');
  const tip = document.createElement('span');
  tip.className = 'tip';
  tip.hidden = true;
  tip.id = input.id + '-help';
  tip.setAttribute('role', 'tooltip');
  input.setAttribute('aria-describedby', tip.id);
  button.setAttribute('aria-describedby', tip.id);
  const title = document.createElement('strong');
  title.textContent = name;
  tip.append(title, text);
  if (detail) {
    const footer = document.createElement('small');
    footer.textContent = detail;
    tip.append(footer);
  }

  function show() {
    clearTimeout(timer);
    if (current?.button === button) return;
    closeHelp();
    const rect = button.getBoundingClientRect();
    current = {button, tip, rect};
    button.setAttribute('aria-expanded', 'true');
    tip.hidden = false;
    const panel = button.closest('aside')?.getBoundingClientRect();
    const w = tip.offsetWidth, h = tip.offsetHeight;
    const gap = 10;
    let x = rect.left + (rect.width - w) / 2;
    let y = rect.top - h - gap;
    if (panel && panel.left > w + 2 * gap) {
      x = panel.left - w - gap;
      y = rect.top + (rect.height - h) / 2;
    } else if (y < gap) y = rect.bottom + gap;
    tip.style.left = Math.max(gap, Math.min(x, innerWidth - w - gap)) + 'px';
    tip.style.top = Math.max(gap, Math.min(y, innerHeight - h - gap)) + 'px';
  }
  function leave() {
    if (!pinned && current?.button === button) timer = setTimeout(closeHelp, 160);
  }
  button.onpointerenter = e => { if (!pinned && e.pointerType !== 'touch') show(); };
  button.onfocus = () => { if (button.matches(':focus-visible')) show(); };
  button.onblur = () => { if (current?.button === button) closeHelp(); };
  button.onpointerleave = tip.onpointerleave = leave;
  tip.onpointerenter = () => clearTimeout(timer);
  button.onclick = () => {
    if (pinned === button) return closeHelp();
    show();
    pinned = button;
  };
  return [button, tip];
}

document.addEventListener('pointerdown', e => {
  if (current && e.target !== current.button && !current.tip.contains(e.target)) closeHelp();
});
document.addEventListener('keydown', e => { if (e.key === 'Escape') closeHelp(); });
// Focus can queue a scroll event before the tip opens. Only dismiss it
// when its anchor has actually moved since we measured it.
window.addEventListener('scroll', () => {
  if (!current) return;
  const {button, rect} = current;
  const pos = button.getBoundingClientRect();
  if (pos.top !== rect.top || pos.left !== rect.left) closeHelp();
}, true);
window.addEventListener('resize', closeHelp);
