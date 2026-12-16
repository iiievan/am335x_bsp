#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "tusb.h"
#include "device/dcd.h"
#include "device/usbd_pvt.h"

#if defined(AM335X_MSC_TRACE) && AM335X_MSC_TRACE
#include "msc_trace.h"
enum { kOut = 0x01, kIn = 0x81, kSector = 512, kStartLba = 64 };
static uint32_t trace_tag, trace_op, trace_total, trace_bytes;
static unsigned trace_commands, trace_statuses, trace_io_open;
void am335x_msc_trace(msc_trace_kind_t kind, uint8_t ep, uint32_t a, uint32_t b,
                      uint32_t c, uint32_t d) {
    if (kind == MSC_TRACE_CBW) {
        assert(ep == kOut && !trace_io_open);
        trace_op = a;
        trace_tag = b;
        trace_total = c;
        trace_bytes = 0;
        ++trace_commands;
    } else if (kind == MSC_TRACE_IO_BEGIN) {
        assert(!trace_io_open && d == trace_tag);
        trace_io_open = 1;
    } else if (kind == MSC_TRACE_IO_END) {
        assert(trace_io_open && d == trace_tag);
        trace_io_open = 0;
        trace_bytes += b;
    } else if (kind == MSC_TRACE_CSW_ARM || kind == MSC_TRACE_CSW_DONE) {
        assert(ep == kIn && a == trace_tag && b == 0 && c == 0);
        if (trace_op == SCSI_CMD_WRITE_10 || trace_op == SCSI_CMD_READ_10) {
            assert(trace_bytes == trace_total && d == trace_total);
        }
        if (kind == MSC_TRACE_CSW_DONE) {
            ++trace_statuses;
        }
    }
}
#else
enum { kOut = 0x03, kIn = 0x83, kSector = 512, kStartLba = 64 };
#endif
static uint8_t* queued_buf;
static uint16_t queued_len;
static uint8_t queued_ep;
static bool halted_in;
static bool halted_out;
static uint32_t total_written;
static uint32_t total_read;
static uint32_t write_calls;

bool usbd_open_edpt_pair(uint8_t rhport, uint8_t const* desc, uint8_t count,
                         uint8_t type, uint8_t* out, uint8_t* in) {
    (void)rhport;
    (void)desc;
    assert(count == 2 && type == TUSB_XFER_BULK);
    *out = kOut;
    *in = kIn;
    return true;
}

bool usbd_edpt_xfer(uint8_t rhport, uint8_t ep, uint8_t* buf, uint16_t len, bool is_isr) {
    (void)rhport;
    assert(!is_isr && queued_ep == 0);
    queued_ep = ep;
    queued_buf = buf;
    queued_len = len;
    return true;
}

bool usbd_edpt_busy(uint8_t rhport, uint8_t ep) {
    (void)rhport;
    return queued_ep == ep;
}

bool usbd_edpt_stalled(uint8_t rhport, uint8_t ep) {
    (void)rhport;
    return ep == kIn ? halted_in : halted_out;
}

void usbd_edpt_stall(uint8_t rhport, uint8_t ep) {
    (void)rhport;
    if (ep == kIn) {
        halted_in = true;
    } else {
        assert(ep == kOut);
        halted_out = true;
    }
}

void dcd_event_handler(dcd_event_t const* event, bool is_isr) {
    (void)event;
    (void)is_isr;
    assert(false);  // Synchronous full-buffer writes do not enqueue extra events.
}

void usbd_defer_func(osal_task_func_t fn, void* param, bool is_isr) {
    (void)fn;
    (void)param;
    (void)is_isr;
    assert(false);
}

bool tud_control_xfer(uint8_t rhport, tusb_control_request_t const* req,
                      void* buf, uint16_t len) {
    (void)rhport;
    (void)req;
    (void)buf;
    (void)len;
    return true;
}

bool tud_control_status(uint8_t rhport, tusb_control_request_t const* req) {
    return tud_control_xfer(rhport, req, NULL, 0);
}

bool tud_msc_test_unit_ready_cb(uint8_t lun) {
    return lun == 0;
}

void tud_msc_capacity_cb(uint8_t lun, uint32_t* count, uint16_t* size) {
    assert(lun == 0);
    *count = 32768;
    *size = kSector;
}

int32_t tud_msc_read10_cb(uint8_t lun, uint32_t lba, uint32_t offset, void* buf,
                          uint32_t size) {
    assert(lun == 0 && offset == 0 && size != 0 && size % kSector == 0);
    assert(lba == kStartLba + total_read / kSector);
    for (uint32_t i = 0; i < size; ++i) {
        ((uint8_t*)buf)[i] = (uint8_t)((total_read + i) / kSector);
    }
    total_read += size;
    return (int32_t)size;
}

int32_t tud_msc_write10_cb(uint8_t lun, uint32_t lba, uint32_t offset, uint8_t* buf,
                           uint32_t size) {
    assert(lun == 0 && offset == 0 && size != 0 && size % kSector == 0);
    assert(lba == kStartLba + total_written / kSector);
    for (uint32_t i = 0; i < size; ++i) {
        assert(buf[i] == (uint8_t)((total_written + i) / kSector));
    }
    total_written += size;
    ++write_calls;
    return (int32_t)size;
}

int32_t tud_msc_scsi_cb(uint8_t lun, uint8_t const cmd[16], void* buf, uint16_t size) {
    (void)lun;
    (void)cmd;
    (void)buf;
    (void)size;
    return -1;
}

static bool complete(xfer_result_t result, uint32_t len) {
    const uint8_t ep = queued_ep;
    assert(ep && len <= queued_len);
    queued_ep = 0;
    return mscd_xfer_cb(0, ep, result, len);
}

static void rw_command(uint32_t tag, uint16_t blocks, bool read) {
    assert(queued_ep == kOut && queued_len == sizeof(msc_cbw_t));
    const uint32_t lba = kStartLba + (read ? total_read : total_written) / kSector;
    msc_cbw_t cbw = {0};
    cbw.signature = MSC_CBW_SIGNATURE;
    cbw.tag = tag;
    cbw.total_bytes = (uint32_t)blocks * kSector;
    cbw.cmd_len = 10;
    cbw.dir = read ? 0x80u : 0u;
    cbw.command[0] = read ? SCSI_CMD_READ_10 : SCSI_CMD_WRITE_10;
    cbw.command[2] = (uint8_t)(lba >> 24);
    cbw.command[3] = (uint8_t)(lba >> 16);
    cbw.command[4] = (uint8_t)(lba >> 8);
    cbw.command[5] = (uint8_t)lba;
    cbw.command[7] = (uint8_t)(blocks >> 8);
    cbw.command[8] = (uint8_t)blocks;
    memcpy(queued_buf, &cbw, sizeof(cbw));
    assert(complete(XFER_RESULT_SUCCESS, sizeof(cbw)));
}

int main(void) {
    uint8_t desc[23] = {
        9, TUSB_DESC_INTERFACE, 1, 0, 2, TUSB_CLASS_MSC, MSC_SUBCLASS_SCSI, MSC_PROTOCOL_BOT, 0,
        7, TUSB_DESC_ENDPOINT, kOut, TUSB_XFER_BULK, 64, 0, 0,
        7, TUSB_DESC_ENDPOINT, kIn, TUSB_XFER_BULK, 64, 0, 0
    };
    mscd_init();
    assert(mscd_open(0, (tusb_desc_interface_t const*)desc, sizeof(desc)) == sizeof(desc));

    // 128 SCSI WRITE(10) commands of 128 sectors each: 8 MiB.
    for (uint32_t tag = 1; tag <= 128; ++tag) {
        rw_command(tag, 128, false);
        uint32_t left = 65536;
        while (left) {
            assert(queued_ep == kOut);
            uint16_t size = queued_len;
            assert(size == (left < CFG_TUD_MSC_EP_BUFSIZE ? left : CFG_TUD_MSC_EP_BUFSIZE));
            for (uint32_t i = 0; i < size; ++i) {
                queued_buf[i] = (uint8_t)((total_written + i) / kSector);
            }
            assert(complete(XFER_RESULT_SUCCESS, size));
            left -= size;
        }
        assert(queued_ep == kIn && queued_len == sizeof(msc_csw_t));
        msc_csw_t csw;
        memcpy(&csw, queued_buf, sizeof(csw));
        assert(csw.signature == MSC_CSW_SIGNATURE && csw.tag == tag);
        assert(csw.status == MSC_CSW_STATUS_PASSED && csw.data_residue == 0);
        assert(complete(XFER_RESULT_SUCCESS, sizeof(csw)));
    }
    assert(total_written == 8u * 1024u * 1024u);

    // Read the same logical 8 MiB back through the real MSC class.
    uint32_t received = 0;
    for (uint32_t tag = 1001; tag <= 1128; ++tag) {
        rw_command(tag, 128, true);
        uint32_t left = 65536;
        while (left) {
            assert(queued_ep == kIn);
            const uint16_t size = queued_len;
            assert(size == (left < CFG_TUD_MSC_EP_BUFSIZE ? left : CFG_TUD_MSC_EP_BUFSIZE));
            for (uint32_t i = 0; i < size; ++i) {
                assert(queued_buf[i] == (uint8_t)((received + i) / kSector));
            }
            received += size;
            assert(complete(XFER_RESULT_SUCCESS, size));
            left -= size;
        }
        assert(queued_ep == kIn && queued_len == sizeof(msc_csw_t));
        msc_csw_t csw;
        memcpy(&csw, queued_buf, sizeof(csw));
        assert(csw.signature == MSC_CSW_SIGNATURE && csw.tag == tag);
        assert(csw.status == MSC_CSW_STATUS_PASSED && csw.data_residue == 0);
        assert(complete(XFER_RESULT_SUCCESS, sizeof(csw)));
    }
    assert(total_read == received && total_read == total_written);

    // The short READ CAPACITY response seen in the failing hardware trace.
    msc_cbw_t capacity = {0};
    capacity.signature = MSC_CBW_SIGNATURE;
    capacity.tag = 2000;
    capacity.total_bytes = 8;
    capacity.dir = 0x80;
    capacity.cmd_len = 10;
    capacity.command[0] = SCSI_CMD_READ_CAPACITY_10;
    assert(queued_ep == kOut && queued_len == sizeof(capacity));
    memcpy(queued_buf, &capacity, sizeof(capacity));
    assert(complete(XFER_RESULT_SUCCESS, sizeof(capacity)));
    assert(queued_ep == kIn && queued_len == 8);
    assert(complete(XFER_RESULT_SUCCESS, 8));
    assert(queued_ep == kIn && queued_len == sizeof(msc_csw_t));
    msc_csw_t capacity_csw;
    memcpy(&capacity_csw, queued_buf, sizeof(capacity_csw));
    assert(capacity_csw.signature == MSC_CSW_SIGNATURE && capacity_csw.tag == capacity.tag);
    assert(capacity_csw.status == MSC_CSW_STATUS_PASSED && capacity_csw.data_residue == 0);
    assert(complete(XFER_RESULT_SUCCESS, sizeof(capacity_csw)));

    // A failed DCD transfer with a non-zero partial length must not write the medium.
    const uint32_t calls_before = write_calls;
    rw_command(129, 128, false);
    assert(!complete(XFER_RESULT_FAILED, 64));
    assert(write_calls == calls_before && halted_in && halted_out && queued_ep == 0);
    // CLEAR_FEATURE alone is not a BOT reset.
    tusb_control_request_t req = {0};
    req.bmRequestType = 0x02;
    req.bRequest = TUSB_REQ_CLEAR_FEATURE;
    req.wValue = TUSB_REQ_FEATURE_EDPT_HALT;
    req.wIndex = kOut;
    halted_out = false;
    assert(mscd_control_xfer_cb(0, CONTROL_STAGE_SETUP, &req));
    assert(halted_out && queued_ep == 0);
    // BOT reset + clear halt enables the next CBW.
    req.bmRequestType = 0x21;
    req.bRequest = MSC_REQ_RESET;
    req.wValue = 0;
    req.wIndex = 1;
    assert(mscd_control_xfer_cb(0, CONTROL_STAGE_SETUP, &req));
    req.bmRequestType = 0x02;
    req.bRequest = TUSB_REQ_CLEAR_FEATURE;
    req.wIndex = kIn;
    halted_in = false;
    assert(mscd_control_xfer_cb(0, CONTROL_STAGE_SETUP, &req));
    req.wIndex = kOut;
    halted_out = false;
    assert(mscd_control_xfer_cb(0, CONTROL_STAGE_SETUP, &req));
    assert(queued_ep == kOut && queued_len == sizeof(msc_cbw_t));
#if defined(AM335X_MSC_TRACE) && AM335X_MSC_TRACE
    assert(trace_commands == 258 && trace_statuses == 257 && !trace_io_open);
    puts("MSC class trace: tags, media byte counts, CSW residue and completion PASS");
#endif
    printf("MSC BOT: WRITE/READ 8 MiB each, READ CAPACITY, chunk=%u, writes=%lu, failure/reset: PASS\n",
           (unsigned)CFG_TUD_MSC_EP_BUFSIZE, (unsigned long)write_calls);
    return 0;
}
