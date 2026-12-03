import {onOff, pressure, temperature} from "zigbee-herdsman-converters/lib/modernExtend";

export default {
    fingerprint: [{modelID: "OpenRoom-ZB", manufacturerName: "OpenRoom"}],
    model: "OpenRoom-ZB",
    vendor: "OpenRoom",
    description: "OpenRoom Node LED, temperature and pressure",
    extend: [
        onOff({powerOnBehavior: false, configureReporting: false}),
        temperature({reporting: false}),
        pressure({reporting: false}),
    ],
    // Powtarza konfigurację sprawdzoną ręcznie w laboratorium i pobiera wartości początkowe.
    configure: async (device, coordinator) => {
        for (const [id, cluster, attribute, min, change] of [
            [1, "genOnOff", "onOff", 0, undefined],
            [2, "msTemperatureMeasurement", "measuredValue", 5, 10],
            [3, "msPressureMeasurement", "measuredValue", 5, 1],
        ]) {
            const endpoint = device.getEndpoint(id);
            if (!endpoint) {
                throw new Error(`OpenRoom-ZB: missing endpoint ${id}; re-interview after the firmware update`);
            }
            await endpoint.bind(cluster, coordinator);
            const report = {attribute, minimumReportInterval: min, maximumReportInterval: 60};
            if (change !== undefined) {
                report.reportableChange = change;
            }
            await endpoint.configureReporting(cluster, [report]);
            await endpoint.read(cluster, [attribute]);
        }
    },
};
