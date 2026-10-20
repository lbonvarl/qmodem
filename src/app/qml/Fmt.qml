pragma Singleton
import QtQuick

// Formatting helpers shared by every page.
QtObject {
    function missing(v) {
        return v === undefined || v === null || v === "" || (typeof v === "number" && isNaN(v))
    }
    function dash(v) {
        return missing(v) ? "—" : String(v)
    }
    function num(v, digits) {
        if (missing(v)) return "—"
        const n = Number(v)
        return isNaN(n) ? String(v) : n.toFixed(digits === undefined ? 0 : digits)
    }
    function signed(v, digits) {
        if (missing(v)) return "—"
        const n = Number(v)
        return (n > 0 ? "+" : "") + n.toFixed(digits === undefined ? 0 : digits)
    }
    function bytes(n) {
        if (missing(n)) return "—"
        n = Number(n)
        const units = ["B", "KiB", "MiB", "GiB", "TiB"]
        let i = 0
        while (n >= 1024 && i < units.length - 1) { n /= 1024; i++ }
        return (i === 0 ? n.toFixed(0) : n.toFixed(n < 10 ? 2 : 1)) + " " + units[i]
    }
    function rate(bytesPerSecond) {
        if (missing(bytesPerSecond)) return "—"
        const bits = Number(bytesPerSecond) * 8
        if (bits >= 1e6) return (bits / 1e6).toFixed(2) + " Mbit/s"
        if (bits >= 1e3) return (bits / 1e3).toFixed(1) + " kbit/s"
        return bits.toFixed(0) + " bit/s"
    }
    function coord(v, isLat) {
        if (missing(v)) return "—"
        const n = Number(v)
        const hemi = isLat ? (n >= 0 ? "N" : "S") : (n >= 0 ? "E" : "W")
        return Math.abs(n).toFixed(6) + "° " + hemi
    }
    function dms(v, isLat) {
        if (missing(v)) return "—"
        let n = Math.abs(Number(v))
        const d = Math.floor(n)
        const mFloat = (n - d) * 60
        const m = Math.floor(mFloat)
        const s = (mFloat - m) * 60
        const hemi = isLat ? (Number(v) >= 0 ? "N" : "S") : (Number(v) >= 0 ? "E" : "W")
        return d + "°" + String(m).padStart(2, "0") + "'" + s.toFixed(2).padStart(5, "0") + "\" " + hemi
    }
    function duration(sec) {
        if (missing(sec) || sec < 0) return "—"
        sec = Number(sec)
        if (sec < 60) return sec.toFixed(1) + " s"
        const m = Math.floor(sec / 60)
        return m + " min " + Math.round(sec % 60) + " s"
    }
    // MCC-MNC of a serving cell. The state keeps both as numbers, so an MNC's leading zeros
    // (010) come from a full PLMN string of the state when one agrees with them.
    function plmn(srv, nwinfo) {
        if (!srv || missing(srv.mcc)) return undefined
        const mcc = String(srv.mcc).padStart(3, "0")
        if (missing(srv.mnc)) return mcc
        for (const full of [srv.plmn, nwinfo ? nwinfo.plmn : undefined]) {
            const s = String(full || "")
            if (/^\d{5,6}$/.test(s) && s.slice(0, 3) === mcc && Number(s.slice(3)) === Number(srv.mnc))
                return mcc + "-" + s.slice(3)
        }
        return mcc + "-" + String(srv.mnc).padStart(2, "0")
    }
    function mhz(v) {
        return missing(v) ? "—" : Number(v).toFixed(1) + " MHz"
    }
    function upperFirst(s) {
        s = dash(s)
        return s.length ? s.charAt(0).toUpperCase() + s.slice(1) : s
    }
}
