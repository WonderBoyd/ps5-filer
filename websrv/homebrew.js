async function main() {
    return {
        mainText: "PS5Filer",
        secondaryText: "Dual-Pane File Browser & FTP Server",
        onclick: async () => {
            await ApiClient.launchApp(window.workingDir + "/eboot.elf");
            return true;
        }
    };
}
