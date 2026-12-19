/*
 * MIT License
 *
 * Copyright (c) 2020 Alexey Edelev <semlanik@gmail.com>
 *
 * This file is part of QtGrbl project https://github.com/semlanik/qtgrbl
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy of this
 * software and associated documentation files (the "Software"), to deal in the Software
 * without restriction, including without limitation the rights to use, copy, modify,
 * merge, publish, distribute, sublicense, and/or sell copies of the Software, and
 * to permit persons to whom the Software is furnished to do so, subject to the following
 * conditions:
 *
 * The above copyright notice and this permission notice shall be included in all copies
 * or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR
 * PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE
 * FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
 * OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */
import QtQuick
import QtGrbl
import QtQml.StateMachine as DSM

import PolicyStateMachine

PolicyStateMachine {
    id: root
    // Defaults serve the application; tests supply fake I/O and shorter waits.
    property var serial: GrblSerial
    property var engine: GrblEngine
    property int portReadyDelay: 3000
    property int statusDelay: 1000
    property int identifyDelay: 2000
    // Fallbacks: readSettings and identify advance as soon as the engine reports.
    property int settingsDelay: 4000
    // Bounds the fallbacks (3 + 1 + 2 + 4 s) with margin for the enumerations.
    property int initializationTimeout: 15000
    property string connectionError: ""
    // $$ and $G postponed because GRBL could not answer them while connecting.
    property bool queriesDeferred: false
    initialState: disconnected
    running: true
    signal toggleConnect()

    function stateForMachine() {
        if (!engine.grblStatus.isValid)
            return unknown
        switch (engine.grblStatus.grblState) {
        case GrblStatus.Idle: return idle
        case GrblStatus.Run: return runningState
        case GrblStatus.Alarm: return alarm
        case GrblStatus.Hold: return hold
        case GrblStatus.Jog: return jog
        case GrblStatus.Door: return door
        case GrblStatus.Check: return check
        case GrblStatus.Home: return home
        case GrblStatus.Sleep: return sleep
        default: return unknown
        }
    }

    // Without a reset on port open, GRBL may be busy. Hold, Door and Sleep suspend
    // its main loop (line commands get no reply), Home blocks it until homing
    // ends, and Run rejects $$ with error:8. The others answer $$ and $G.
    function acceptsQueries() {
        switch (engine.grblStatus.grblState) {
        case GrblStatus.Idle:
        case GrblStatus.Alarm:
        case GrblStatus.Jog:
        case GrblStatus.Check:
            return true
        default:
            return false
        }
    }

    // $I needs IDLE or ALARM (grbl/system.c:173); Jog and Check answer only $$ and $G.
    function acceptsIdentify() {
        return engine.grblStatus.grblState === GrblStatus.Idle
                || engine.grblStatus.grblState === GrblStatus.Alarm
    }

    // A controller connected while it could not answer $I is identified on reaching
    // idle or alarm; the backend orders the queries.
    function identifyLate() {
        runDeferredQueries()
        if (!engine.identified)
            engine.identify()
    }

    // M5 and M9 in the last $G. While Idle that is what GRBL drives: QtGrbl
    // sends no override that changes the outputs without the modal state, and the
    // backend asks $G again when a report's A: shows other outputs.
    function accessoriesStopped() {
        const modal = engine.gcodeState
        return modal.isValid && modal.spindleState === GrblGCodeState.SpindleStop
                && modal.coolantState === GrblGCodeState.CoolantOff
    }

    function runDeferredQueries() {
        if (!queriesDeferred || !acceptsQueries())
            return
        queriesDeferred = false
        engine.requestSettings()
        engine.updateGCodeState()
    }

    PolicyState {
        id: disconnected
        stateMachine: root
        name: "disconnected"
        onEntered: {
            root.serial.updatePortList()
            root.engine.resetState()
        }
        DSM.SignalTransition {
            targetState: connecting
            signal: root.toggleConnect
        }
    }

    PolicyState {
        id: connecting
        name: "connecting"
        stateMachine: root
        initialState: openPort
        onEntered: {
            root.connectionError = ""
            root.queriesDeferred = false
        }
        // connected subscribes again; other exits must stop polling.
        onExited: root.engine.unsubscribeStatusUpdate()
        // Bound the entire handshake, including an open without a result and
        // missing/invalid settings or modal-state responses.
        DSM.TimeoutTransition {
            targetState: disconnecting
            timeout: root.initializationTimeout
            onTriggered: root.connectionError = qsTr("Timed out while initializing GRBL.")
        }
        DSM.SignalTransition {
            targetState: disconnected
            signal: root.serial.isConnectedChanged
            guard: !root.serial.isConnected
            onTriggered: root.connectionError = qsTr("GRBL connection is unavailable.")
        }
        PolicyState {
            id: openPort
            name: "openPort"
            stateMachine: root
            onEntered: root.serial.connectPort()
            DSM.SignalTransition {
                targetState: portReady
                signal: root.serial.isConnectedChanged
                guard: root.serial.isConnected
            }
        }
        PolicyState {
            id: portReady
            name: "portReady"
            stateMachine: root
            DSM.TimeoutTransition {
                targetState: readStatus
                timeout: root.portReadyDelay
            }
        }
        PolicyState {
            id: readStatus
            name: "readStatus"
            stateMachine: root
            onEntered: root.engine.subscribeStatusUpdate()
            DSM.SignalTransition {
                targetState: identify
                signal: root.engine.grblStatus.isValidChanged
                guard: root.engine.grblStatus.isValid && root.acceptsIdentify()
            }
            DSM.SignalTransition {
                targetState: readSettings
                signal: root.engine.grblStatus.isValidChanged
                guard: root.engine.grblStatus.isValid && !root.acceptsIdentify()
                       && root.acceptsQueries()
            }
            DSM.SignalTransition {
                targetState: connected
                signal: root.engine.grblStatus.isValidChanged
                guard: root.engine.grblStatus.isValid && !root.acceptsQueries()
                onTriggered: root.queriesDeferred = true
            }
            // No report, or only invalid ones: keep the previous handshake.
            DSM.TimeoutTransition {
                targetState: readSettings
                timeout: root.statusDelay
            }
        }
        PolicyState {
            id: identify
            name: "identify"
            stateMachine: root
            onEntered: {
                if (!root.engine.identified)
                    root.engine.identify()
            }
            // Identified already (a banner on port open) or at once: no identifiedChanged
            // follows while this state listens.
            DSM.SignalTransition {
                targetState: readSettings
                signal: identify.entered
                guard: root.engine.identified
            }
            DSM.SignalTransition {
                targetState: readSettings
                signal: root.engine.identifiedChanged
                guard: root.engine.identified
            }
            // The backend never holds the transport for $I: going on cannot wedge the queries.
            DSM.TimeoutTransition {
                targetState: readSettings
                timeout: root.identifyDelay
            }
        }
        PolicyState {
            id: readSettings
            name: "readSettings"
            stateMachine: root
            onEntered: root.engine.requestSettings()
            DSM.SignalTransition {
                targetState: readGCodeState
                signal: root.engine.settingsLoadedChanged
                guard: root.engine.settingsLoaded
            }
            DSM.TimeoutTransition {
                targetState: readGCodeState
                timeout: root.settingsDelay
            }
        }
        PolicyState {
            id: readGCodeState
            name: "readGCodeState"
            stateMachine: root
            onEntered: root.engine.updateGCodeState()
            DSM.SignalTransition {
                targetState: connected
                signal: root.engine.gcodeState.isValidChanged
                guard: root.serial.isConnected && root.engine.gcodeState.isValid
            }
        }
        DSM.SignalTransition {
            targetState: disconnecting
            signal: root.toggleConnect
        }
    }

    PolicyState {
        id: connected
        name: "connected"
        stateMachine: root
        initialState: root.stateForMachine()
        onEntered: root.engine.subscribeStatusUpdate()
        onExited: {
            root.engine.clearSettings()
            root.engine.unsubscribeStatusUpdate()
        }
        PolicyState {
            id: connectedProxy
            name: "connectedProxy"
            stateMachine: root
            // isValidChanged is emitted after each complete parse and on clear().
            // State-enum notifications alone miss an unchanged Idle after reconnect
            // and cannot detect a malformed report with an unchanged enum.
            DSM.SignalTransition {
                targetState: root.stateForMachine()
                signal: root.engine.grblStatus.isValidChanged
                // Not the name: inside idle, currentState names a substate.
                guard: !root.stateForMachine().active
            }
            PolicyState {
                id: unknown
                name: "unknown"
                stateMachine: root
            }
            PolicyState {
                id: idle
                name: "idle"
                stateMachine: root
                initialState: root.accessoriesStopped() ? accessoriesOff : accessoriesOn
                onEntered: root.identifyLate()
                // Probing needs the spindle and coolant off. An unread modal
                // state counts as on; its change to valid re-emits both signals.
                PolicyState {
                    id: accessoriesOff
                    name: "accessoriesOff"
                    stateMachine: root
                    DSM.SignalTransition {
                        targetState: accessoriesOn
                        signal: root.engine.gcodeState.spindleStateChanged
                        guard: !root.accessoriesStopped()
                    }
                    DSM.SignalTransition {
                        targetState: accessoriesOn
                        signal: root.engine.gcodeState.coolantStateChanged
                        guard: !root.accessoriesStopped()
                    }
                }
                PolicyState {
                    id: accessoriesOn
                    name: "accessoriesOn"
                    stateMachine: root
                    DSM.SignalTransition {
                        targetState: accessoriesOff
                        signal: root.engine.gcodeState.spindleStateChanged
                        guard: root.accessoriesStopped()
                    }
                    DSM.SignalTransition {
                        targetState: accessoriesOff
                        signal: root.engine.gcodeState.coolantStateChanged
                        guard: root.accessoriesStopped()
                    }
                }
            }
            PolicyState {
                id: hold
                name: "hold"
                stateMachine: root
            }
            PolicyState {
                id: runningState
                name: "running"
                stateMachine: root
            }
            PolicyState {
                id: jog
                name: "jog"
                stateMachine: root
                onEntered: root.runDeferredQueries()
            }
            PolicyState {
                id: alarm
                name: "alarm"
                stateMachine: root
                onEntered: root.identifyLate()
            }
            PolicyState {
                id: door
                name: "door"
                stateMachine: root
            }
            PolicyState {
                id: check
                name: "check"
                stateMachine: root
                onEntered: root.runDeferredQueries()
            }
            PolicyState {
                id: home
                name: "home"
                stateMachine: root
            }
            PolicyState {
                id: sleep
                name: "sleep"
                stateMachine: root
            }
        }
        DSM.SignalTransition {
            targetState: disconnected
            signal: root.serial.isConnectedChanged
            guard: !root.serial.isConnected
            onTriggered: root.connectionError = qsTr("GRBL connection lost.")
        }
        DSM.SignalTransition {
            targetState: disconnecting
            signal: root.toggleConnect
        }
    }
    PolicyState {
        id: disconnecting
        name: "disconnecting"
        stateMachine: root
        onEntered: root.serial.disconnectPort()
        DSM.SignalTransition {
            targetState: disconnected
            signal: root.serial.isConnectedChanged
            guard: !root.serial.isConnected
        }
        // Closing an already-closed port emits no isConnectedChanged signal.
        DSM.SignalTransition {
            targetState: disconnected
            signal: disconnecting.entered
            guard: !root.serial.isConnected
        }
    }
}
