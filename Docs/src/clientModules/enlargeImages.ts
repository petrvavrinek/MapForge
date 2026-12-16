/** Opens a screenshot at full size in a dialog. Docs images are wider than the text column, so their labels are small in the page. */
function openImage(image: HTMLImageElement): void {
  const dialog = document.createElement('dialog');
  dialog.className = 'enlarged-image';
  dialog.setAttribute('aria-label', image.alt);
  const copy = document.createElement('img');
  copy.src = image.currentSrc || image.src;
  copy.alt = image.alt;
  const close = document.createElement('button');
  close.type = 'button';
  close.textContent = 'Close';
  dialog.append(close, copy);
  dialog.addEventListener('click', () => dialog.close());
  dialog.addEventListener('close', () => {
    dialog.remove();
    image.focus();
  });
  document.body.append(dialog);
  dialog.showModal();
}

export function onRouteDidUpdate(): void {
  document.querySelectorAll<HTMLImageElement>('.markdown img:not([role])').forEach((image) => {
    image.tabIndex = 0;
    image.setAttribute('role', 'button');
    image.setAttribute('aria-label', `Enlarge image: ${image.alt}`);
    image.addEventListener('click', () => openImage(image));
    image.addEventListener('keydown', (event) => {
      if (event.key === 'Enter' || event.key === ' ') {
        event.preventDefault();
        openImage(image);
      }
    });
  });
}
