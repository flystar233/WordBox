"use strict";

const WordBoxSerial = (() => {
  const chunkSize = 0x8000;
  const wait = milliseconds => new Promise(resolve => setTimeout(resolve, milliseconds));

  async function resetToFirmware(transport) {
    // Keep the boot strap inactive and pulse RTS. esptool-js 0.7.1 only releases RTS.
    await transport.setDTR(false);
    await transport.setRTS(true);
    await wait(200);
    await transport.setRTS(false);
    await wait(200);
  }

  function requestPort() {
    if (!navigator.serial) {
      throw new Error("请用桌面版 Chrome 或 Edge 打开这个 HTML，再连接词匣。");
    }
    return navigator.serial.requestPort({ filters: [{ usbVendorId: 0x303a, usbProductId: 0x1001 }] });
  }

  async function readDevice(port, onStatus) {
    const { ESPLoader, Transport } = await wordBoxEspReady;
    const transport = new Transport(port);
    const terminal = { clean() {}, write() {}, writeLine() {} };
    const loader = new ESPLoader({ transport, baudrate: 460800, terminal });
    let connected = false, result, failure, resetFailed = false;
    try {
      onStatus("正在连接词匣，设备会短暂重启…");
      await loader.main("usb_reset");
      connected = true;
      if (loader.chip?.CHIP_NAME !== "ESP32-C3" || !loader.IS_STUB) {
        throw new Error("所选串口不是可读取的词匣 ESP32-C3。");
      }
      result = await WordBoxDevice.loadStudiedWords(async ranges => {
        const data = [];
        for (const [address, size] of ranges) {
          const bytes = new Uint8Array(size);
          for (let offset = 0; offset < size; offset += chunkSize) {
            const length = Math.min(chunkSize, size - offset);
            const segment = await loader.readFlash(address + offset, length);
            // esptool-js 0.7.1 leaves the stub's digest frame on the wire.
            const digest = await transport.read(5000);
            if (segment.length !== length || digest.length !== 16 ||
                !md5.array(segment).every((byte, i) => byte === digest[i])) {
              throw new Error("读取校验失败，地址 0x" + (address + offset).toString(16) + "。请重新连接后再试。");
            }
            bytes.set(segment, offset);
          }
          data.push(bytes);
        }
        return data;
      }, onStatus);
    } catch (error) {
      failure = error;
    } finally {
      if (port.readable || port.writable) {
        try { await resetToFirmware(transport); }
        catch { resetFailed = true; }
        try { await transport.disconnect(); }
        catch (error) { failure ||= error; }
      }
    }
    if (failure) {
      if (!connected) throw new Error("无法连接词匣。请先唤醒设备，并关闭占用串口的程序。 " + failure.message);
      throw failure;
    }
    return { snapshot: result, resetFailed };
  }

  return { requestPort, readDevice };
})();
