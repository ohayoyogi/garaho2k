use crate::devices::{
    Action, ActionError, CallID, CallStatus, DataNetworkID, DataNetworkStatus, SlotID, SlotStatus,
    State,
};

pub trait Visitor {
    fn visit(self: Box<Self>, state: State) -> (State, bool);
}

pub type ResultSender = futures::channel::oneshot::Sender<Result<(), ActionError>>;

pub enum Event {
    Action(Action, Option<ResultSender>),
    Wait(u32, ResultSender),
    Complete(u32, Result<(), ActionError>),
    StateUpdate(Box<dyn Visitor + Send>),
}

pub enum DBusEvent {
    UpdateSlot(
        SlotID,
        Box<dyn FnOnce(&SlotStatus) -> SlotStatus + Send>,
        ResultSender,
    ),
    UpdateCall(
        CallID,
        Box<dyn FnOnce(&CallStatus) -> CallStatus + Send>,
        ResultSender,
    ),
    RemoveCall(CallID, ResultSender),
    UpdateNet(
        DataNetworkID,
        Box<dyn FnOnce(&DataNetworkStatus) -> DataNetworkStatus + Send>,
        ResultSender,
    ),
    RemoveNet(DataNetworkID, ResultSender),
}
