use crate::devices::{Action, ActionError, SlotID, SlotStatus, State};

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
}
