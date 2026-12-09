export default function Msg({ m }) {
  return <div className={'msg ' + (m ? (m.ok ? 'ok' : 'bad') : '')} aria-live="polite">{m && m.text}</div>;
}
