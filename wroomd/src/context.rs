use crate::event::{Event, Visitor};
use crate::devices::{Action, ActionError, SlotID, SlotStatus, State};
use futures::channel::{mpsc, oneshot};

pub struct StateVisitor<T, F>
where
    F: Fn(State) -> (State, T),
{
    sender: oneshot::Sender<T>,
    handler: F,
}

impl<T, F> Visitor for StateVisitor<T, F>
where
    F: Fn(State) -> (State, T),
{
    fn visit(self: Box<Self>, state: State) -> (State, bool) {
        let (state, response) = (self.handler)(state);
        (state, self.sender.send(response).is_ok())
    }
}

#[derive(Clone)]
pub struct StateContext {
    sender: mpsc::UnboundedSender<Event>,
}

impl StateContext {
    pub fn new() -> (Self, mpsc::UnboundedReceiver<Event>) {
        let (sender, receiver) = mpsc::unbounded();
        (StateContext { sender }, receiver)
    }

    /// If awaiting these methods blocks the event loop, they will never complete!

    pub async fn action(&self, action: Action) -> Result<(), ActionError> {
        let (tx, rx) = oneshot::channel::<Result<(), ActionError>>();
        let result = self
            .sender
            .clone()
            .unbounded_send(Event::Action(action, Some(tx)));
        match result {
            Ok(_) => match rx.await {
                Ok(r) => r,
                Err(e) => Err(ActionError::Other(format!(
                    "waiting for action failed: {e}"
                ))),
            },
            Err(e) => Err(ActionError::Other(format!("failed to send action: {e}"))),
        }
    }

    pub async fn wait(&self, token: u32) -> Result<(), ActionError> {
        let (tx, rx) = oneshot::channel::<Result<(), ActionError>>();
        let result = self
            .sender
            .clone()
            .unbounded_send(Event::Wait(token, tx));
        match result {
            Ok(_) => match rx.await {
                Ok(r) => r,
                Err(e) => Err(ActionError::Other(format!(
                    "waiting for completion failed: {e}"
                ))),
            },
            Err(e) => Err(ActionError::Other(format!("failed to send completion token: {e}"))),
        }
    }

    pub async fn complete(
        &self,
        token: u32,
        result: Result<(), ActionError>,
    ) -> Result<(), ActionError>
    {
        self
            .sender
            .clone()
            .unbounded_send(Event::Complete(token, result))
            .map_err(|e| ActionError::Other(format!("failed to send completion: {e}")))
    }

    pub async fn with<T>(
        &self,
        handler: impl Fn(State) -> (State, T) + Send + 'static,
    ) -> Result<T, ActionError>
    where
        T: Send + 'static,
    {
        let (tx, rx) = oneshot::channel::<T>();
        let result = self
            .sender
            .clone()
            .unbounded_send(Event::StateUpdate(Box::new(StateVisitor {
                sender: tx,
                handler,
            })));
        match result {
            Ok(_) => rx
                .await
                .map_err(|e| ActionError::Other(format!("state update returned error: {e}"))),
            Err(e) => Err(ActionError::Other(format!(
                "failed to send state handler: {e}"
            ))),
        }
    }

    pub async fn update_slot(
        &self,
        id: SlotID,
        handler: impl FnOnce(&SlotStatus) -> SlotStatus + Send + 'static,
    ) -> Result<(), ActionError>
    {
        let (tx, rx) = oneshot::channel::<Result<(), ActionError>>();
        let result = self
            .sender
            .clone()
            .unbounded_send(Event::UpdateSlot(id, Box::new(handler), tx));
        match result {
            Ok(_) => match rx.await {
                Ok(r) => r,
                Err(e) => Err(ActionError::Other(format!(
                    "waiting for slot update failed: {e}"
                ))),
            },
            Err(e) => Err(ActionError::Other(format!(
                "failed to send slot update: {e}"
            ))),
        }
    }
}
