import { contextBridge, ipcRenderer,} from 'electron'

contextBridge.exposeInMainWorld(
  'tiles',
  {
    firmware: {
      choose: () => ipcRenderer.invoke('firmware:choose'),
      install: () => ipcRenderer.invoke('firmware:install'),
      onStatus: (callback: (status: unknown) => void) => {
        const listener = (_event: Electron.IpcRendererEvent, status: unknown) => callback(status)
        ipcRenderer.on('firmware:status', listener)
        return () => ipcRenderer.removeListener('firmware:status', listener)
      },
    },
    project: {
      open: () => ipcRenderer.invoke('project:open'),
      save: (project: unknown, saveAs = false) =>
        ipcRenderer.invoke('project:save', project, saveAs),
      reset: () => ipcRenderer.invoke('project:new'),
    },
    usb: {
      putPreset: (slot: number, bytes: number[]) => ipcRenderer.invoke('usb:preset-put', slot, bytes),
      uploadDrumSample: (sample: unknown) => ipcRenderer.invoke('usb:sample-upload', sample),
      list: () =>
        ipcRenderer.invoke('usb:list'),

      connect: (
        vendorId: number,
        productId: number,
      ) =>
        ipcRenderer.invoke(
          'usb:connect',
          vendorId,
          productId,
        ),

      disconnect: () =>
        ipcRenderer.invoke(
          'usb:disconnect',
        ),

      onChanged: (
        callback: (devices: unknown[]) => void,
      ) => {
        const listener = (
          _event: Electron.IpcRendererEvent,
          devices: unknown[],
        ) => {
          callback(devices)
        }

        ipcRenderer.on(
          'usb:changed',
          listener,
        )

        return () => {
          ipcRenderer.removeListener(
            'usb:changed',
            listener,
          )
        }
      },
      command: (
        command: string,
        multiLine = false,
        ) =>
        ipcRenderer.invoke(
            'usb:command',
            command,
            multiLine,
        ),
    },
  },
)