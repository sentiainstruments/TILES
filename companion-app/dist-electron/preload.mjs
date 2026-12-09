let electron = require("electron");
//#region src/main/preload.ts
electron.contextBridge.exposeInMainWorld("tiles", {
	firmware: {
		choose: () => electron.ipcRenderer.invoke("firmware:choose"),
		install: () => electron.ipcRenderer.invoke("firmware:install"),
		onStatus: (callback) => {
			const listener = (_event, status) => callback(status);
			electron.ipcRenderer.on("firmware:status", listener);
			return () => electron.ipcRenderer.removeListener("firmware:status", listener);
		}
	},
	project: {
		open: () => electron.ipcRenderer.invoke("project:open"),
		save: (project, saveAs = false) => electron.ipcRenderer.invoke("project:save", project, saveAs),
		reset: () => electron.ipcRenderer.invoke("project:new")
	},
	usb: {
		uploadDrumSample: (sample) => electron.ipcRenderer.invoke("usb:sample-upload", sample),
		list: () => electron.ipcRenderer.invoke("usb:list"),
		connect: (vendorId, productId) => electron.ipcRenderer.invoke("usb:connect", vendorId, productId),
		disconnect: () => electron.ipcRenderer.invoke("usb:disconnect"),
		onChanged: (callback) => {
			const listener = (_event, devices) => {
				callback(devices);
			};
			electron.ipcRenderer.on("usb:changed", listener);
			return () => {
				electron.ipcRenderer.removeListener("usb:changed", listener);
			};
		},
		command: (command, multiLine = false) => electron.ipcRenderer.invoke("usb:command", command, multiLine)
	}
});
//#endregion
