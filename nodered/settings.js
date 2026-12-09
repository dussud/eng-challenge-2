// Node-RED settings for the team 13 dashboard. This folder is the Node-RED user directory:
// start it with .\tools\dashboard.ps1 (or: node-red --userDir nodered --settings nodered/settings.js).
// Everything not set here uses Node-RED's defaults.
module.exports = {
    uiPort: process.env.PORT || 1880,

    // The flow lives in the repo, so deploying from the editor updates the tracked file.
    flowFile: "bioreactor-flow.json",
    flowFilePretty: true,

    // The MQTT login is written to bioreactor-flow_cred.json by tools\dashboard.ps1, copied from
    // gateway\arduino_secrets.h. That file is git-ignored, so it is stored unencrypted.
    credentialSecret: false,

    editorTheme: {
        projects: { enabled: false },
        tours: false,
    },
};
